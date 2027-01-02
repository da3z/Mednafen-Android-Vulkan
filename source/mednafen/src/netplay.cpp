/* Mednafen - Multi-system Emulator
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 */

#include "mednafen.h"

#include <zlib.h>
#include <trio/trio.h>

#include <algorithm>
#include <map>

#include "netplay.h"
#include "netplay-driver.h"
#include "general.h"
#include <mednafen/string/string.h>
#include "state.h"
#include "movie.h"
#include <mednafen/hash/md5.h>
#include <mednafen/hash/sha256.h>
#include <mednafen/Time.h>
#include <mednafen/net/Net.h>
#include "mempatcher.h"

#include "MemoryStream.h"

#include "driver.h"

#ifdef WANT_N64_EMU
 #include "n64/netplay.h"
#endif

#ifdef WANT_PCE_EMU
 #include "pce/pce.h"
#endif

namespace Mednafen
{

static std::unique_ptr<Net::Connection> Connection;

int MDFNnetplay=0;

static std::map<std::string, uint32> PlayersList;
static std::string OurNick;

static bool Joined = false;
static uint32 LocalPlayersMask = 0;
static uint32 LocalInputMask = 0;
static uint32 LocalInputStateSize = 0;
static uint32 TotalInputStateSize = 0;
static uint8 PortVtoLVMap[16];
static uint8 PortLVtoVMap[16];
static bool PaddingOnlyPort[16];
static std::vector<uint8> PreNPPortDataPortData[16];
static std::vector<uint8> PostEmulatePortData[16];

// Simple commands have no data except SET_MEDIA's four little-endian words.
struct PendingCommand
{
 uint8 cmd;
 uint8 media[16];
};

enum class StateKind { Manual, Automatic, Correction };

static unsigned CDStartupDelay()
{
 #ifdef WANT_PCE_EMU
 if(!strcmp(MDFNGameInfo->shortname, "pce"))
  return MDFN_IEN_PCE::PCE_NetplayStartupDelay();
 #endif
 return 0;
}

// Protocol 3 broadcasts LOADSTATE to everyone, including its sender. A
// request for a joining player must not supersede an in-flight manual load.
struct StateTransfer
{
 bool requested = false;
 enum class Sender { Unknown, Local, Remote };
 Sender pce_sender = Sender::Unknown;
 bool joining = false;
 bool initial_roster = true;
 bool retried_join = false;
 bool game_key_changed = false;
 bool join_warning = false;
 uint32 join_time = 0;
 unsigned rejoin_delay = 0;
 // The server announces occupants in slot order and reuses the first
 // vacancy. At our own join every slot before ours is occupied. Tracking
 // just that prefix is enough to know which players precede us, even
 // after renames, controller changes and out-of-order departures.
 std::vector<std::string> earlier_slots;
 std::string requested_from;
 // Established players can replace a sender that leaves during a join.
 // A newcomer must never offer its still-local game to the group.
 std::vector<std::string> newcomers;
 unsigned replacement_delay = 0;
 std::string legacy_host;
 unsigned recent_join_state = 0;
 unsigned watching = 0;
 unsigned retry_delay = 0;
 std::unique_ptr<MemoryStream> crossed_load;
 std::vector<PendingCommand> join_commands;
 bool pce_reset = false;
 StateMemory memory = StateMemory::Complete;
 bool pending_power_state = false;
 unsigned pce_frames = 0;
 StateKind last_sent = StateKind::Manual;
 std::vector<sha256_digest> echoes;
 std::unique_ptr<MemoryStream> newer;
 std::vector<PendingCommand> correction_commands;
 PendingCommand pending_command = {};
 unsigned pending_frames = 0;

 void WaitForCommand(uint8 cmd, const void* media = nullptr)
 {
  // Only the most recent request matters: the server processes a single
  // client's commands in order. Bound the wait if a command is declined.
  pending_command.cmd = cmd;
  if(media)
   memcpy(pending_command.media, media, sizeof(pending_command.media));
  pending_frames = 120;
 }

 void StopWatching()
 {
  watching = retry_delay = replacement_delay = 0;
  newcomers.clear();
  requested_from.clear();
  crossed_load.reset();
  join_commands.clear();
 }

 unsigned EarlierPlayers() const
 {
  return std::count_if(earlier_slots.begin(), earlier_slots.end(), [](const std::string& s){ return !s.empty(); });
 }

 void PlayerJoined(const std::string& nick)
 {
  if(!Joined)
  {
   earlier_slots.push_back(nick);
   if(requested_from.empty())
    requested_from = nick;
   return;
  }

  // The server asks the first occupied slot for a state *before* it
  // assigns the newcomer. Only that client gets REQUEST_STATE.
  if(!requested)
  {
   if(initial_roster)
   {
    // On a return to a vacated slot, YOUJOINED can come first.
    joining = true;
    if(requested_from.empty())
     requested_from = nick;
   }
   if(!joining)
   {
    if(!watching)
    {
     StopWatching();
     for(const auto& player : earlier_slots)
      if(!player.empty())
      {
       requested_from = player;
       break;
      }
    }
    newcomers.push_back(nick);
    pce_sender = Sender::Unknown;
    watching = std::max(watching, 120U);
   }
  }
  auto vacant = std::find(earlier_slots.begin(), earlier_slots.end(), std::string());
  if(vacant != earlier_slots.end())
   *vacant = nick;
 }

 void Rename(const std::string& old_name, const std::string& new_name)
 {
  if(legacy_host == old_name)
   legacy_host = new_name;
  if(requested_from == old_name)
   requested_from = new_name;
  std::replace(earlier_slots.begin(), earlier_slots.end(), old_name, new_name);
  std::replace(newcomers.begin(), newcomers.end(), old_name, new_name);
 }

 void PlayerLeft(const std::string& nick)
 {
  std::replace(earlier_slots.begin(), earlier_slots.end(), nick, std::string());
  if(legacy_host == nick)
   legacy_host.clear();
  pce_sender = Sender::Unknown;
  if(joining)
  {
   // Allow another established client to answer first. Protocol 3 has
   // no client-to-server request for a fresh state. If only stock players
   // remain, the server can prompt them again on a single fresh join.
   if(!rejoin_delay && nick == requested_from && PlayersList.size() > 1)
    rejoin_delay = 90 + 12 * EarlierPlayers();
   return;
  }

  const auto it = std::find(newcomers.begin(), newcomers.end(), nick);
  if(it != newcomers.end())
  {
   newcomers.erase(it);
   if(newcomers.empty())
    StopWatching();
  }
  else if(watching && !newcomers.empty())
  {
   // REQUEST_STATE goes to just one existing client. If that client
   // disconnects, the server may never issue another request. With one
   // established player left, only we can supply the missing snapshot.
   // In a larger group, give the selected sender time and stagger backups.
   if(PlayersList.size() == newcomers.size() + 1)
    replacement_delay = 1;
   else if(nick == requested_from)
    replacement_delay = 1 + 15 * EarlierPlayers();
   watching = std::max(watching, replacement_delay + 1);
  }
  else
   StopWatching();
 }

 bool PrimaryPCESender() const
 {
  // Prefer the player selected by the server. If a stock client had
  // that role in our pair, it cannot send a post-reset state itself.
  if(pce_sender != Sender::Unknown)
   return pce_sender == Sender::Local;
  const auto ahead = EarlierPlayers();
  return !ahead || (ahead == 1 && !legacy_host.empty() &&
                    std::find(earlier_slots.begin(), earlier_slots.end(), legacy_host) != earlier_slots.end());
 }

 void SchedulePCEState(unsigned frames)
 {
  pce_frames = frames;
  if(!PrimaryPCESender())
  {
   // A second automatic state would rewind everybody a second time.
   // Allow a full second for a known sender, or a shorter grace period
   // after a roster change. Separate backups by about 250ms at 60Hz.
   pce_frames += (pce_sender == Sender::Remote ? 60 : 0) + 15 * EarlierPlayers();
  }
 }

 static void TrackCommand(std::vector<PendingCommand>& v, uint8 cmd, const uint8* media, bool keep)
 {
  // Keep only the latest reset/power and last accepted position of each
  // drive, in server order, in case the older snapshot undoes them.
  v.erase(std::remove_if(v.begin(), v.end(), [media](const PendingCommand& e)
  {
   return media ? e.cmd == MDFNNPCMD_SET_MEDIA && !memcmp(e.media, media, 4) : e.cmd != MDFNNPCMD_SET_MEDIA;
  }), v.end());

  if(keep)
  {
   PendingCommand e = { cmd, {} };
   if(media)
    memcpy(e.media, media, sizeof(e.media));
   v.push_back(e);
  }
 }

 void ObserveCommand(uint8 cmd, const uint8* media = nullptr)
 {
  // A stock host takes the join snapshot immediately on REQUEST_STATE.
  TrackCommand(join_commands, cmd, media, (joining || watching) && echoes.empty());

  // Until a correction comes back, the local machine still reflects the
  // stale snapshot. A reset of that machine would lose the corrected tray
  // position. Replay the command on the corrected machine via the server.
  if((last_sent == StateKind::Correction && !echoes.empty() && !newer) ||
     (newer && echoes.empty()))
   TrackCommand(correction_commands, cmd, media, true);
 }

 void RememberChange(bool loaded = false)
 {
  if(crossed_load)
  {
   // This participant was already playing when a third player joined.
   // Include any subsequent accepted command in the pending local F7.
   crossed_load.reset(new MemoryStream(65536));
   MDFNSS_SaveNetplay(crossed_load.get());
  }
  if(last_sent == StateKind::Manual || echoes.empty() || MDFNGameInfo->SaveStateAltersState)
   return;
  // A subsequent manual load replaces the whole machine. It supersedes
  // any commands recorded against the old one, even during a correction.
  if(loaded)
   correction_commands.clear();
  else if(last_sent == StateKind::Correction && !newer)
   return;

  // A newer command crossed a join or post-reset state on the wire. We
  // can't retract the packet. Preserve the result after the core has
  // applied the command, without forwarding data supplied by a peer.
  newer.reset(new MemoryStream(65536));
  MDFNSS_SaveNetplay(newer.get());
 }
};
static StateTransfer Transfer;
static constexpr size_t MaxPendingStates = 16;

// Called once, on the game's first actual access, never by peeks, saves
// or temporary loads. Only request work here; serialization and network
// traffic must wait until the emulator has reached a frame boundary.
void Netplay_ImplicitMemoryAccess() noexcept
{
 if(Transfer.memory == StateMemory::ImplicitZero)
  Transfer.memory = StateMemory::NeedsSync;
}

bool MDFNI_NetplayCommandReady(bool needs_current_state)
{
 if(!Joined || Transfer.joining || Transfer.echoes.size() >= MaxPendingStates)
  return false;

 // F5 and drive operations need the result of the previous command. Also
 // wait between reset/power requests so that repeated identical commands
 // can't acknowledge one another. Independent F7s can still be pipelined.
 return !needs_current_state || (!Transfer.pending_frames && Transfer.echoes.empty() &&
         !Transfer.pce_frames && Transfer.join_commands.empty() && !Transfer.crossed_load);
}

static std::unique_ptr<uint8[]> incoming_buffer;	// TotalInputStateSize + 1
static std::unique_ptr<uint8[]> outgoing_buffer;	// 1 + LocalInputStateSize + 4

static void RebuildPortVtoVMap(const uint32 PortDevIdx[])
{
 const unsigned NumPorts = MDFNGameInfo->PortInfo.size();

 memset(PortVtoLVMap, 0xFF, sizeof(PortVtoLVMap));
 memset(PortLVtoVMap, 0xFF, sizeof(PortLVtoVMap));
 LocalInputMask = 0;

 for(unsigned x = 0; x < NumPorts; x++)
 {
  if(LocalPlayersMask & (1U << x))
  {
   for(unsigned n = 0; n <= x; n++)
   {
    auto const* IDII_N = &MDFNGameInfo->PortInfo[n].DeviceInfo[PortDevIdx[n]].IDII;
    auto const* IDII_X = &MDFNGameInfo->PortInfo[x].DeviceInfo[PortDevIdx[x]].IDII;

    if(PortLVtoVMap[n] == 0xFF && IDII_N == IDII_X)
    {
     PortLVtoVMap[n] = x;
     PortVtoLVMap[x] = n;
     // Mouse capture and keyboard focus depend on the local bindings,
     // which can be on a different port after a swap or takeover.
     LocalInputMask |= 1U << n;
     break;
    }
   }
  }
 }
}

static void SetLPM(const uint32 v, const uint32 PortDevIdx[], const uint32 PortLen[])
{
 LocalPlayersMask = v;
 LocalInputStateSize = 0; 

 for(unsigned x = 0; x < MDFNGameInfo->PortInfo.size(); x++)
 {
  if(LocalPlayersMask & (1U << x))
   LocalInputStateSize += PortLen[x];
 }

 outgoing_buffer.reset(nullptr);
 outgoing_buffer.reset(new uint8[1 + LocalInputStateSize + 4]);

 RebuildPortVtoVMap(PortDevIdx);
 //
 MDFND_NetplaySetHints(true, Connection->CanReceive(), LocalInputMask);
}


static void NetError(const char *format, ...)
{
 char *temp = NULL;
 va_list ap;

 va_start(ap, format);
 temp = trio_vaprintf(format, ap);
 va_end(ap);

 MDFND_NetplayText(temp, false);
 MDFNI_NetplayDisconnect();
 free(temp);
}

static void NetPrintText(const char* format, ...) MDFN_FORMATSTR(gnu_printf, 1, 2);
static void NetPrintText(const char* format, ...)
{
 char *temp = NULL;
 va_list ap;

 va_start(ap, format);
 temp = trio_vaprintf(format, ap);
 va_end(ap);

 MDFND_NetplayText(temp, false);
 free(temp);
}

static void SendData(const void *data, uint32 len)
{
 do
 {
  int32 sent = Connection->Send(data, len);
  assert(sent >= 0);

  data = (uint8*)data + sent;
  len -= sent;

  if(len)
  {
   if(MDFND_CheckNeedExit())
    throw MDFN_Error(0, _("Mednafen exit pending."));

   Connection->CanSend(50000);
  }
 } while(len);
}

// Input frames can continue even when the selected player never answers.
// Conversely a stalled TCP stream can stop halfway through the first state,
// so a frame counter alone cannot bound the wait. Never restart a running
// game, or interrupt a large state that is still making progress.
static constexpr uint32 InitialStateTimeoutMS = 12000;
struct InitialStateStalled {};

static void RecvData(void *data, uint32 len)
{
 uint32 last_progress = 0;
 bool waiting = false;
 do
 {
  int32 received = Connection->Receive(data, len);
  assert(received >= 0);

  data = (uint8*)data + received;
  len -= received;

  if(len)
  {
   if(MDFND_CheckNeedExit())
    throw MDFN_Error(0, _("Mednafen exit pending."));

   if(Transfer.joining && !Transfer.retried_join && !Transfer.game_key_changed)
   {
    const uint32 now = Time::MonoMS();
    if(received || !waiting)
    {
     last_progress = now;
     waiting = true;
    }
    else if(now - last_progress >= InitialStateTimeoutMS)
     throw InitialStateStalled();
   }
   Connection->CanReceive(50000);
  }
 } while(len);

 MDFND_NetplaySetHints(true, Connection->CanReceive(), LocalInputMask);
}


struct login_data_t
{
 uint8 gameid[16];
 uint8 password[16];

 uint8 protocol_version;
 uint8 total_controllers;
 uint8 padding0[2];

 uint8 emu_name_len[4];			// Length of emulator name and version string(up to 64 bytes) - (note that any non-0
					// bytes < 0x20 in this string will be replaced by 0x20).

 uint8 padding1[8];

 uint8 controller_data_size[16];

 uint8 padding3[16];

 uint8 controller_type[16];

 uint8 local_players;
};

#if 0
// WIP, mostly just ideas now, nothing to justify implementing it.
struct p4_login_data_t
{
 uint8 magic[16];		// MEDNAFEN_NETPLAY
 uint8 protocol_version[4];	// uint32

 //
 //
 //
 uint8 password[16];		//
 uint8 nickname[256];		//

 //
 //
 //
 uint8 game_id[32];
 uint8 emu_id[256];

 uint8 total_controllers;	// Total number of controllers(max 32)
 uint8 controller_type[32];
 uint8 controller_data_size[32];
 uint8 local_controllers;	// Number of local controllers.
};
#endif

static void NetplayStart(const uint32 PortDeviceCache[16], const uint32 PortDataLenCache[16])
{
 const char *emu_id = PACKAGE " " MEDNAFEN_VERSION;
 const uint32 local_players = MDFN_GetSettingUI("netplay.localplayers");
 const std::string nickname = MDFN_GetSettingS("netplay.nick");
 const std::string game_key = MDFN_GetSettingS("netplay.gamekey");
 const std::string connect_password = MDFN_GetSettingS("netplay.password");
 login_data_t *ld = NULL;
 std::vector<uint8> sendbuf;

 NetPrintText(_("*** Sending initialization data to server."));

 PlayersList.clear();
 MDFNSS_ClearNetplaySlots();
#ifdef WANT_N64_EMU
 if(!strcmp(MDFNGameInfo->shortname, "n64"))
  MDFN_IEN_N64::NetplayBegin();
#endif
 MDFNnetplay = true;

 sendbuf.resize(4 + sizeof(login_data_t) + nickname.size() + strlen(emu_id));

 MDFN_en32lsb(&sendbuf[0], sendbuf.size() - 4);
 ld = (login_data_t*)&sendbuf[4];

 if(game_key.size())
 {
  md5_context md5;
  uint8 md5out[16];

  md5.starts();
  md5.update(MDFNGameInfo->MD5, 16);
  md5.update((uint8 *)game_key.c_str(), game_key.size());
  md5.finish(md5out);
  memcpy(ld->gameid, md5out, 16);
 }
 else
  memcpy(ld->gameid, MDFNGameInfo->MD5, 16);

 if(connect_password != "")
 {
  md5_context md5;
  uint8 md5out[16];

  md5.starts();
  md5.update((uint8*)connect_password.c_str(), connect_password.size());
  md5.finish(md5out);
  memcpy(ld->password, md5out, 16);
 }

 assert(MDFNGameInfo->PortInfo.size() <= 16);

 ld->protocol_version = 3;

 // Set input device number thingies here.
 ld->total_controllers = MDFNGameInfo->PortInfo.size(); // Total number of ports

 MDFN_en32lsb(ld->emu_name_len, strlen(emu_id));

 // Controller data sizes.
 for(unsigned x = 0; x < MDFNGameInfo->PortInfo.size(); x++)
  ld->controller_data_size[x] = PortDataLenCache[x];

 // Controller types
 for(unsigned x = 0; x < MDFNGameInfo->PortInfo.size(); x++)
  ld->controller_type[x] = PortDeviceCache[x];	// FIXME: expand controller_type from 8-bit -> 32-bit

 ld->local_players = local_players;

 if(nickname != "")
  memcpy(&sendbuf[4 + sizeof(login_data_t)], nickname.c_str(), nickname.size());

 memcpy(&sendbuf[4 + sizeof(login_data_t) + nickname.size()], emu_id, strlen(emu_id));

 SendData(&sendbuf[0], sendbuf.size());

 TotalInputStateSize = 0;
 for(unsigned x = 0; x < MDFNGameInfo->PortInfo.size(); x++)
  TotalInputStateSize += PortDataLenCache[x];

 // Hack so the server can always encode its command data length properly(a matching "hack" exists in the server).
 if(TotalInputStateSize < 4)
  TotalInputStateSize = 4;

 incoming_buffer.reset(nullptr);
 incoming_buffer.reset(new uint8[TotalInputStateSize + 1]);

 SetLPM(0, PortDeviceCache, PortDataLenCache);
 Joined = false;

 //
 //
 //
 for(unsigned x = 0; x < MDFNGameInfo->PortInfo.size(); x++)
 {
  // A device consisting entirely of padding has no player input. Keep
  // its required bit pattern even while the server sends idle zeroes.
  // Mixed layouts (buttons plus padding) always use the actual wire data.
  const auto& layout = MDFNGameInfo->PortInfo[x].DeviceInfo[PortDeviceCache[x]].IDII;
  PaddingOnlyPort[x] = std::all_of(layout.begin(), layout.end(), [](const InputDeviceInputInfoStruct& i)
  {
   return i.Type == IDIT_PADDING0 || i.Type == IDIT_PADDING1;
  });
  PreNPPortDataPortData[x].assign(PortDataLenCache[x], 0);
  PostEmulatePortData[x].assign(PortDataLenCache[x], 0);
 }

 MDFN_FlushGameCheats(0);	/* Save our pre-netplay cheats. */

 if(MDFNMOV_IsPlaying())		/* Recording's ok during netplay, playback is not. */
  MDFNMOV_Stop();

 NetPrintText(_("*** Connection established."));

 if(game_key.size())
  NetPrintText(_("** Using game key: %s"), game_key.c_str());
 //printf("%d\n", TotalInputStateSize);
 //
 //
 MDFND_NetplaySetHints(true, Connection->CanReceive(), LocalInputMask);
}

static void SendCommand(uint8 cmd, uint32 len, const void* data = NULL)
{
 outgoing_buffer[0] = cmd;
 memset(&outgoing_buffer[1], 0, LocalInputStateSize);
 MDFN_en32lsb(&outgoing_buffer[1 + LocalInputStateSize], len);
 SendData(&outgoing_buffer[0], LocalInputStateSize + 1 + 4);

 if(data != NULL)
 {
  SendData(data, len);
 }
}

bool NetplaySendCommand(uint8 cmd, uint32 len, const void* data)
{
 try
 {
  SendCommand(cmd, len, data);
  if(cmd == MDFNNPCMD_RESET || cmd == MDFNNPCMD_POWER)
   Transfer.WaitForCommand(cmd);
  else if(cmd == MDFNNPCMD_SET_MEDIA && len == sizeof(Transfer.pending_command.media) && data)
   Transfer.WaitForCommand(cmd, data);
 }
 catch(std::exception &e)
 {
  NetError("%s", e.what());
  return(false);
 }
 return(true);
}

static std::string GenerateMPSString(uint32 mps, bool ctlr_string = false)
{
 std::string ret;

 if(!mps)
 {
  if(!ctlr_string)
   ret = _("a lurker");
 }
 else
 {
  ret = ctlr_string ? ((mps == round_up_pow2(mps)) ? _("controller") : _("controllers")) : ((mps == round_up_pow2(mps)) ? _("player") : _("players"));

  for(unsigned i = 0; i < 16; i++)
  {
   if(mps & (1U << i))
   {
    char tmp[16];
    trio_snprintf(tmp, sizeof(tmp), " %u", i + 1);
    ret += tmp;
   }
  }
 }

 return ret;
}

static void MDFNI_NetplayList(void)
{
 try
 {
  for(auto& it : PlayersList)
  {
   NetPrintText(_("** <%s> is %s"), it.first.c_str(), GenerateMPSString(it.second).c_str());
  }
 }
 catch(std::exception &e)
 {
  NetError("%s", e.what());
 }
}


static void MDFNI_NetplayPing(void)
{
 try
 {
  uint64 now_time;

  now_time = Time::MonoMS();

  // Endianness doesn't matter, since it will be echoed back only to us.
  SendCommand(MDFNNPCMD_ECHO, sizeof(now_time), &now_time);
 }
 catch(std::exception &e)
 {
  NetError("%s", e.what());
 }
}
#if 0
static void MDFNI_NetplayIntegrity(void)
{
 try
 {
  SendCommand(MDFNNPCMD_INTEGRITY, 0);
 }
 catch(std::exception &e)
 {
  NetError("%s", e.what());
 }
}
#endif
static void MDFNI_NetplayText(const char *text)
{
 try
 {
  uint32 len;

  if(!Joined) return;

  len = strlen(text);

  SendCommand(MDFNNPCMD_TEXT, len, text);
 }
 catch(std::exception &e)
 {
  NetError("%s", e.what());
 }
}

static void MDFNI_NetplayChangeNick(const char* newnick)
{
 try
 {
  uint32 len;

  if(!Joined) return;

  len = strlen(newnick);

  SendCommand(MDFNNPCMD_SETNICK, len, newnick);
 }
 catch(std::exception &e)
 {
  NetError("%s", e.what());
 }
}

static void MDFNI_NetplayQuit(const char *quit_message)
{
 try
 {
  SendCommand(MDFNNPCMD_QUIT, strlen(quit_message), quit_message);
 }
 catch(std::exception &e)
 {
  NetError("%s", e.what());
 }
}

static void RetryInitialState(bool sender_left)
{
 if(Transfer.retried_join || Transfer.game_key_changed)
 {
  if(!Transfer.join_warning)
   MDFND_NetplayText(_("** Still waiting for the initial game state. Check your game key and use /connect to retry."), false);
  Transfer.join_warning = true;
  return;
 }

 MDFND_NetplayText(sender_left ? _("** A player left before the initial state arrived. Retrying the join once.") :
                                _("** Initial game state transfer stalled. Retrying the join once."), false);
 MDFNI_NetplayQuit("Retrying initial state transfer");
 MDFNI_NetplayConnect();
 Transfer.retried_join = true;
}


//
// Integrity checking is experimental, and needs work to function properly(in the emulator cores).
//
static int SendIntegrity(void)
{
 MemoryStream sm(65536);
 md5_context md5;
 uint8 digest[16];

 // Do not do a raw/data-only state for speed, due to lack of endian and bool conversion.
 MDFNSS_SaveSM(&sm, false);

 md5.starts();
 md5.update(sm.map(), sm.size());
 md5.finish(digest);

 SendCommand(MDFNNPCMD_INTEGRITY_RES, 16, digest);

 return(1);
}


// Compressed size includes the four-byte uncompressed size field.
static constexpr uint32 MaxCompressedStateSize = 8 * 1024 * 1024;

static std::vector<uint8> CompressState(MemoryStream& sm, bool automatic = false)
{
 if(sm.size() > NetplayMaxStateSize)
  throw MDFN_Error(0, _("Uncompressed save state data is too large: %llu"), (unsigned long long)sm.size());

 const uint32 len = sm.size();
 uLongf clen = compressBound(len);
 std::vector<uint8> cbuf(4 + clen);
 MDFN_en32lsb(cbuf.data(), len);
 // Standard zlib streams, with lower CPU cost for automatic responses.
 // The original Windows clients use level 7 for every state (RFC 1950
 // FLEVEL=3); levels 5 and 6 give FLEVEL=1 and 2 respectively.
 if(compress2(cbuf.data() + 4, &clen, sm.map(), len, automatic ? 5 : 6) != Z_OK)
  throw MDFN_Error(0, _("Error compressing netplay save state."));

 if(clen + 4 > MaxCompressedStateSize)
  throw MDFN_Error(0, _("Compressed save state data is too large: %u"), (unsigned)(clen + 4));

 cbuf.resize(4 + clen);
 return cbuf;
}

static void SendStatePacket(const std::vector<uint8>& cbuf, StateKind kind)
{
 // Identical F7s can be in flight together. Track them in order without
 // retaining multiple megabytes per request. Only the latest one can win.
 Transfer.echoes.push_back(sha256(cbuf.data(), cbuf.size()));
 Transfer.last_sent = kind;
 SendCommand(MDFNNPCMD_LOADSTATE, cbuf.size(), cbuf.data());
}

static void SendState()
{
 MemoryStream sm(65536);
 MDFNSS_SaveNetplay(&sm);
 SendStatePacket(CompressState(sm, true), StateKind::Automatic);
}

bool NetplaySendState(MemoryStream& state)
{
 if(!Joined)
  throw MDFN_Error(0, _("Not connected to a netplay game."));
 if(Transfer.echoes.size() >= MaxPendingStates)
  throw MDFN_Error(0, _("Waiting for the server to load previous states."));

 auto cbuf = CompressState(state);
 try
 {
  SendStatePacket(cbuf, StateKind::Manual);
 }
 catch(std::exception& e)
 {
  NetError("%s", e.what());
  return false;
 }

 // Our last manual request is ordered after anything we already sent.
 Transfer.pce_frames = 0;
 Transfer.pending_power_state = false;
 Transfer.newer.reset();
 Transfer.correction_commands.clear();
 Transfer.crossed_load.reset();
 Transfer.join_commands.clear();
 return true;
}

static void RecvState(const uint32 clen)
{
 std::vector<uint8> cbuf;

 if(clen < 6) // size field and at least a two-byte zlib header
 {
  throw MDFN_Error(0, _("Compressed save state data is too small: %u"), clen);
 }

 if(clen > MaxCompressedStateSize)
 {
  throw MDFN_Error(0, _("Compressed save state data is too large: %u"), clen);
 }

 cbuf.resize(clen);

 RecvData(&cbuf[0], clen);

 uLongf len = MDFN_de32lsb(&cbuf[0]);
 if(len > NetplayMaxStateSize)
 {
  throw MDFN_Error(0, _("Uncompressed save state data is too large: %llu"), (unsigned long long)len);
 }

 if(len < 32)
  throw MDFN_Error(0, _("Uncompressed save state data is too small: %u"), (unsigned)len);

 MemoryStream sm(len, -1);
 if(uncompress(sm.map(), &len, cbuf.data() + 4, clen - 4) != Z_OK || len != sm.size() ||
    (MDFN_de32lsb(sm.map() + 20) & 0x7FFFFFFF) != len)
  throw MDFN_Error(0, _("Error decompressing netplay save state."));

 // An earlier automatic snapshot may return after a reset. Preserve a
 // completed frame of the new machine whenever one is available. A reset
 // in this same tick has not yet run, so keep its original snapshot.
 if(Transfer.pending_power_state && !Transfer.pce_reset && !CDStartupDelay())
  Transfer.RememberChange();
 Transfer.pending_power_state = false;
 const auto memory = MDFNSS_LoadNetplay(&sm);

 // Use the compression hint for scheduling only. Every state, including
 // an overlapping automatic reply, is still loaded at the server's frame.
 const unsigned level = cbuf[5] >> 6;
 const bool own = !Transfer.echoes.empty() && Transfer.echoes.front() == sha256(cbuf.data(), cbuf.size());
 // Stock PCE and PCE Fast skip an unused Arcade Card bank on load.
 // Another compact state cannot clear stale bytes on those clients. An
 // explicit state (including our own echo) ends the correction, once.
 if(memory != StateMemory::ImplicitZero || Transfer.memory != StateMemory::NeedsSync)
  Transfer.memory = memory;
 // Once an automatic state made it through the server, let that same
 // participant handle subsequent resets until the group changes. A
 // manual load must never appoint a new sender.
 if(level == 1)
  Transfer.pce_sender = own ? StateTransfer::Sender::Local : StateTransfer::Sender::Remote;
 else if(Transfer.requested)
  Transfer.pce_sender = StateTransfer::Sender::Unknown;
 // With multiple stock players there is no sender or purpose on a
 // LOADSTATE. Never guess which one was F7 or reorder the broadcasts.
 if(Transfer.recent_join_state && level == 3 && PlayersList.size() > 2)
  MDFND_NetplayText(_("** Multiple states received during join. Check the result of any manual load."), false);
 Transfer.recent_join_state = (Transfer.joining || Transfer.watching) && level == 3 && PlayersList.size() > 2 ? 60 : 0;
 if(PlayersList.size() == 2 && level == 3)
 {
  for(const auto& player : PlayersList)
   if(player.first != OurNick)
    Transfer.legacy_host = player.first;
 }
 // A third player can join while a non-host's F7 is already in transit.
 // A known stock host must still answer REQUEST_STATE. If our manual echo
 // got here first, keep its local serialization until that reply arrives.
 const bool crossed = Transfer.watching && !Transfer.legacy_host.empty() && Transfer.requested_from == Transfer.legacy_host &&
                      own && level == 2 && Transfer.echoes.size() == 1 && !MDFNGameInfo->SaveStateAltersState;
 if((!Transfer.joining && !Transfer.watching) || level != 3 || !Transfer.echoes.empty())
  Transfer.join_commands.clear();
 else if(Transfer.watching && !Transfer.join_commands.empty())
  // A new client can still be receiving a large state and catching up on
  // input. Allow its retry to reach us first. Any such command cancels ours.
  Transfer.retry_delay = 30 + 8 * Transfer.EarlierPlayers();
 Transfer.requested = false;
 Transfer.joining = false;
 Transfer.initial_roster = false;
 Transfer.requested_from.clear();
 Transfer.newcomers.clear();
 Transfer.replacement_delay = Transfer.rejoin_delay = 0;
 if(Transfer.echoes.empty())
 {
  Transfer.newer.reset();
  Transfer.correction_commands.clear();
 }
 else if(own)
 {
  Transfer.echoes.erase(Transfer.echoes.begin());
  if(Transfer.last_sent == StateKind::Correction)
  {
   // The correction has now been applied on all peers. Reuse the normal
   // join retry path, dropping identical drive positions and letting any
   // later command in this tick cancel a retry before we send it.
   for(const auto& e : Transfer.correction_commands)
   {
    if(e.cmd == MDFNNPCMD_SET_MEDIA && MDFN_MediaMatches(MDFN_de32lsb(e.media), MDFN_de32lsb(e.media + 4),
                                                        MDFN_de32lsb(e.media + 8), MDFN_de32lsb(e.media + 12)))
     continue;
    Transfer.join_commands.push_back(e);
   }
   Transfer.retry_delay = 0;
   Transfer.correction_commands.clear();
  }
  Transfer.last_sent = StateKind::Manual;
 }
 else if(level != 1) // Don't counter another automatic response with a third one.
  Transfer.RememberChange(true);

 // Decide this only after collecting retries. A RESET and an older
 // correction can arrive in one tick. In that case the retried RESET
 // will schedule its own snapshot after the server accepts it.
 if(!Transfer.pce_reset || !Transfer.join_commands.empty())
  Transfer.pce_frames = 0;
 // A stock client's first completed CD frame lacks the next VCE CD
 // deadline. Share a later frame. A power-on snapshot received on its
 // own is safe: no BIOS instruction has executed, and clocks are rebased.
 const unsigned delay = CDStartupDelay();
 if((delay == 1 || (delay && Transfer.pce_reset)) && Transfer.join_commands.empty())
  Transfer.SchedulePCEState(std::max(1U, delay));

 if(crossed)
 {
  Transfer.crossed_load.reset(new MemoryStream(65536));
  MDFNSS_SaveNetplay(Transfer.crossed_load.get());
 }
 else
 {
  if(Transfer.crossed_load && level == 3 && Transfer.echoes.empty())
  {
   Transfer.newer = std::move(Transfer.crossed_load);
   Transfer.join_commands.clear();
  }
  Transfer.crossed_load.reset();
  Transfer.watching = 0;
 }

 if(MDFNMOV_IsRecording())
  MDFNMOV_RecordState();
}

static void ProcessCommand(const uint8 cmd, const uint32 raw_len, const uint32 PortDevIdx[], uint8* const PortData[], const uint32 PortLen[], int NumPorts)
{
  switch(cmd)
  {
   case 0: break; // No command

   default:
   case MDFNNPCMD_RESET:
   case MDFNNPCMD_POWER:
			MDFN_DoSimpleCommand(cmd);
			// Record an emulation command at the frame the server chose.
			if(cmd < 0x40)
			{
			 MDFNMOV_AddCommand(cmd);
			 Transfer.RememberChange();
			}

			// The original PCE core carries a local sub-sample timestamp
			// across loads. VCE::Reset() starts at zero, so a reset can
			// put the CPUs on different instructions. Arrange a shared state
			// that will arrive after the local clocks have been rebased.
			if(cmd == MDFNNPCMD_RESET || cmd == MDFNNPCMD_POWER)
			{
			 Transfer.memory = StateMemory::Complete;
			 if(Transfer.pending_command.cmd == cmd)
			  Transfer.pending_frames = 0;
			 Transfer.ObserveCommand(cmd);
			 if(strcmp(MDFNGameInfo->shortname, "pce"))
			  break;
			 Transfer.pce_reset = true;
			 Transfer.pending_power_state = Transfer.newer || Transfer.crossed_load;
			 Transfer.SchedulePCEState(std::max(1U, CDStartupDelay()));
			}
			break;

   case MDFNNPCMD_INTEGRITY:
			SendIntegrity();
			break;

   case MDFNNPCMD_REQUEST_STATE:
			// Finish processing this tick's commands before taking the
			// snapshot. A subsequent broadcast also serves the newcomer.
			Transfer.requested = true;
			Transfer.pce_sender = StateTransfer::Sender::Local;
	  	 	break;

   case MDFNNPCMD_LOADSTATE:
			RecvState(raw_len);
			MDFN_Notify(MDFN_NOTICE_STATUS, _("Remote state loaded."));
			break;

   case MDFNNPCMD_SET_MEDIA:
			{
			 uint8 buf[4 * 4];

			 if(raw_len != sizeof(buf))
			  throw MDFN_Error(0, _("Invalid media command length: %u"), raw_len);
			 RecvData(buf, sizeof(buf));
			 if(Transfer.pending_command.cmd == cmd && !memcmp(Transfer.pending_command.media, buf, sizeof(buf)))
			  Transfer.pending_frames = 0;

			 if(MDFN_UntrustedSetMedia(MDFN_de32lsb(&buf[0]), MDFN_de32lsb(&buf[4]), MDFN_de32lsb(&buf[8]), MDFN_de32lsb(&buf[12])))
			 {
			  Transfer.ObserveCommand(cmd, buf);
			  Transfer.RememberChange();
			  MDFNMOV_AddCommand(cmd, sizeof(buf), buf);
			 }
			}
			break;

   case MDFNNPCMD_SERVERTEXT:
			{
			 static const uint32 MaxLength = 2000;
                         uint8 neobuf[MaxLength + 1];
                         char *textbuf = NULL;
                         const uint32 totallen = raw_len;

                         if(totallen > MaxLength) // Sanity check
                         {
                          throw MDFN_Error(0, _("Text length is too long: %u"), totallen);
                         }

                         RecvData(neobuf, totallen);

			 neobuf[totallen] = 0;
			 trio_asprintf(&textbuf, "** %s", neobuf);
                         MDFND_NetplayText(textbuf, false);
                         free(textbuf);
			}
			break;

   case MDFNNPCMD_ECHO:
			{
                         uint32 totallen = raw_len;
			 uint64 then_time;
			 uint64 now_time;

			 if(totallen != sizeof(then_time))
			 {
                          throw MDFN_Error(0, _("Echo response length is incorrect size: %u"), totallen);
			 }

                         RecvData(&then_time, sizeof(then_time));

			 now_time = Time::MonoMS();

                         char *textbuf = NULL;
			 trio_asprintf(&textbuf, _("*** Round-trip time: %llu ms"), (unsigned long long)(now_time - then_time));
                         MDFND_NetplayText(textbuf, false);
                         free(textbuf);
			}
			break;

   case MDFNNPCMD_TEXT:
			{
			 static const uint32 MaxLength = 2000;
			 char neobuf[MaxLength + 1];
			 const uint32 totallen = raw_len;
                         uint32 nicklen;
                         bool NetEcho = false;
                         char *textbuf = NULL;

			 if(totallen < 4)
			 {
			  throw MDFN_Error(0, _("Text command length is too short: %u"), totallen);
	  		 }

			 if(totallen > MaxLength) // Sanity check
			 {
                          throw MDFN_Error(0, _("Text command length is too long: %u"), totallen);
			 }

			 RecvData(neobuf, totallen);

			 nicklen = MDFN_de32lsb(neobuf);
			 if(nicklen > (totallen - 4)) // Sanity check
			 {
			  throw MDFN_Error(0, _("Received nickname length is too long: %u"), nicklen);
			 }

                         neobuf[totallen] = 0;

			 if(nicklen)
			 {
			  memmove(neobuf, neobuf + 4, nicklen);
			  neobuf[nicklen] = 0;

			  if(OurNick == neobuf)
			  {
                           trio_asprintf(&textbuf, "> %s", &neobuf[4 + nicklen]);
			   NetEcho = true;
			  }
			  else
			   trio_asprintf(&textbuf, "<%s> %s", neobuf, &neobuf[4 + nicklen]);
			 }
		         else
			 {
			  trio_asprintf(&textbuf, "* %s", &neobuf[4]);
			 }
                         MDFND_NetplayText(textbuf, NetEcho);
			 free(textbuf);
			}
			break;

   case MDFNNPCMD_NICKCHANGED:
			{
			 static const uint32 MaxLength = 2000;
                         char neobuf[MaxLength + 1];
                         char* newnick;
                         char* textbuf = NULL;
			 const uint32 len = raw_len;

                         if(len > MaxLength) // Sanity check
                         {
                          throw MDFN_Error(0, _("Nickname change length is too long: %u"), len);
                         }

                         RecvData(neobuf, len);

			 neobuf[len] = 0;

			 newnick = strchr(neobuf, '\n');

			 if(newnick)
			 {
			  bool IsMeow = false;

			  *newnick = 0;
			  newnick++;

			  if(OurNick == neobuf)
			  {
			   OurNick = newnick;
			   textbuf = trio_aprintf(_("* You are now known as <%s>."), newnick);
			   IsMeow = true;
			  }

			  if(!textbuf)
			   textbuf = trio_aprintf(_("* <%s> is now known as <%s>"), neobuf, newnick);

                          MDFND_NetplayText(textbuf, IsMeow);
			  free(textbuf);

			  // Update players list.
			  {
			   const std::string ons(neobuf);
			   const std::string nns(newnick);

			   if(ons != nns)
			   {
	 	 	    auto ons_it = PlayersList.find(ons);
			    auto nns_it = PlayersList.find(nns);

			    if(ons_it == PlayersList.end() || nns_it != PlayersList.end())
			     MDFND_NetplayText(_("[BUG] Players list state out of sync."), false);
			    else
			    {
			     PlayersList[nns] = ons_it->second;
			     PlayersList.erase(ons_it);
			     Transfer.Rename(ons, nns);
			    }
			   }
			  }
			 }
			}
			break;

    case MDFNNPCMD_CTRL_CHANGE:
			{
			 const uint32 len = raw_len;

			 //
                         // Joined = true;
                         SendCommand(MDFNNPCMD_CTRL_CHANGE_ACK, len);
			 //
			 //
                         LocalInputStateSize = 0;
			 SetLPM(len, PortDevIdx, PortLen);
			}
			break;

   case MDFNNPCMD_CTRLR_SWAP_NOTIF:
			{
			 const uint32 cm = raw_len;
			 char textbuf[512];
			 const uint8 c0 = cm & 0xFF;
			 const uint8 c1 = (cm >> 8) & 0xFF;

			 trio_snprintf(textbuf, sizeof(textbuf), _("* All instances of controllers %u and %u have been swapped."), c0 + 1, c1 + 1);
			 MDFND_NetplayText(textbuf, false);

			 for(auto& it : PlayersList)
			 {
			  uint32 mps = it.second;
			  bool c0b, c1b;

			  // Grab bits first before any clearing.
		 	  c0b = ((c0 < sizeof(mps) * 8) ? ((mps >> c0) & 1) : false);
			  c1b = ((c1 < sizeof(mps) * 8) ? ((mps >> c1) & 1) : false);

			  if(c0 < sizeof(mps) * 8)
			  {
			   mps &= ~((uint32)1 << c0);
			   mps |= (uint32)c1b << c0;
			  }
			  
			  if(c1 < sizeof(mps) * 8)
			  {
			   mps &= ~((uint32)1 << c1);
			   mps |= (uint32)c0b << c1;
			  }

			  it.second = mps;
			 }
			}
			break;

   case MDFNNPCMD_CTRLR_TAKE_NOTIF:
   case MDFNNPCMD_CTRLR_DROP_NOTIF:
   case MDFNNPCMD_CTRLR_DUPE_NOTIF:
			{
			 static const uint32 MaxNicknameLength = 1000;
			 static const uint32 MaxLength = 12 + MaxNicknameLength;
			 const char *fstr = NULL;
			 const uint32 len = raw_len;
			 uint8 ntf_buf[MaxLength + 1];
			 char *textbuf = NULL;

			 if(len < 12)
			  throw MDFN_Error(0, _("Take/drop/dupe notification is too short: %u"), len);

			 if(len > MaxLength)
			  throw MDFN_Error(0, _("Take/drop/dupe notification is too long: %u"), len);

			 RecvData(ntf_buf, len);
			 ntf_buf[len] = 0;

 	 	 	 switch(cmd)
			 {
			  case MDFNNPCMD_CTRLR_TAKE_NOTIF:
			  	fstr = _("* <%s> took all instances of %s, and is now %s.");
				break;

			  case MDFNNPCMD_CTRLR_DUPE_NOTIF:
			 	fstr = _("* <%s> took copies of %s, and is now %s.");
				break;

			  case MDFNNPCMD_CTRLR_DROP_NOTIF:
				fstr = _("* <%s> dropped %s, and is now %s.");
				break;
			 }
                         trio_asprintf(&textbuf, fstr, ntf_buf + 12, GenerateMPSString(MDFN_de32lsb(&ntf_buf[0]), true).c_str(), GenerateMPSString(MDFN_de32lsb(&ntf_buf[4]), false).c_str());
	                 MDFND_NetplayText(textbuf, false);
			 free(textbuf);

			 // Update players list.
			 {
			  auto it = PlayersList.find(std::string((const char*)ntf_buf + 12));

			  if(it == PlayersList.end())
			   MDFND_NetplayText(_("[BUG] Players list state out of sync."), false);
			  else
			  {
			   // TAKE is exclusive. The server notifies us of the new owner's
			   // mask, but doesn't send DROP notifications for previous owners.
			   if(cmd == MDFNNPCMD_CTRLR_TAKE_NOTIF)
			   {
			    const uint32 taken = MDFN_de32lsb(&ntf_buf[0]);
			    for(auto& player : PlayersList)
			     player.second &= ~taken;
			   }
			   it->second = MDFN_de32lsb(&ntf_buf[4]);
			  }
			 }
			}
			break;

   case MDFNNPCMD_YOUJOINED:
   case MDFNNPCMD_YOULEFT:
   case MDFNNPCMD_PLAYERLEFT:
   case MDFNNPCMD_PLAYERJOINED:
			{
			 static const uint32 MaxLength = 2000;
                         uint8 neobuf[MaxLength + 1];
                         char *textbuf = NULL;
			 uint32 mps;
                         std::string mps_string;
			 const uint32 len = raw_len;

			 if(len < 8)
			 {
                          throw MDFN_Error(0, _("Join/Left length is too short: %u"), len);
		         }

                         if(len > MaxLength) // Sanity check
                         {
                          throw MDFN_Error(0, _("Join/Left length is too long: %u"), len);
                         }

                         RecvData(neobuf, len);
			 neobuf[len] = 0; // NULL-terminate the string

			 mps = MDFN_de32lsb(&neobuf[0]);

			 mps_string = GenerateMPSString(mps);

			 if(cmd == MDFNNPCMD_YOULEFT)
			 {
			  trio_asprintf(&textbuf, _("* You have left the game."));
			  SetLPM(0, PortDevIdx, PortLen);
			  Joined = false;
			  Transfer = StateTransfer();
			 }
			 else if(cmd == MDFNNPCMD_YOUJOINED)
			 {
			  OurNick = (char*)neobuf + 8;

                          trio_asprintf(&textbuf, _("* You, %s, have connected as: %s"), neobuf + 8, mps_string.c_str());

			  SetLPM(mps, PortDevIdx, PortLen);
			  Joined = true;
			  Transfer.joining = !PlayersList.empty();
			  Transfer.join_time = Time::MonoMS();

			  SendCommand(MDFNNPCMD_SETFPS, MDFNGameInfo->fps);
			 }
			 else if(cmd == MDFNNPCMD_PLAYERLEFT)
			 {
                                  trio_asprintf(&textbuf, _("* %s(%s) has left"), neobuf + 8, mps_string.c_str());
			 }
			 else
			 {
                                  trio_asprintf(&textbuf, _("* %s has connected as: %s"), neobuf + 8, mps_string.c_str());
			 }

	                 MDFND_NetplayText(textbuf, false);
			 free(textbuf);

			 // Update players list.
			 if(cmd == MDFNNPCMD_YOUJOINED || cmd == MDFNNPCMD_PLAYERJOINED)
			 {
			  if(cmd == MDFNNPCMD_PLAYERJOINED)
			   Transfer.PlayerJoined((const char*)neobuf + 8);
			  PlayersList[std::string((const char*)neobuf + 8)] = mps;
			 }
			 else
			 {
			  auto it = PlayersList.find(std::string((const char*)neobuf + 8));

			  if(it == PlayersList.end())
			   MDFND_NetplayText(_("[BUG] Players list state out of sync."), false);
			  else
			   PlayersList.erase(it);
			  Transfer.PlayerLeft((const char*)neobuf + 8);
			  if(Joined && PlayersList.size() == 1)
			  {
			   // The only other player may have left before its first reply.
			   Transfer.joining = false;
			   Transfer.rejoin_delay = 0;
			   Transfer.join_commands.clear();
			   Transfer.pce_frames = 0;
			   Transfer.memory = StateMemory::Complete;
			  }
			 }
			}
			break;
  }
}

#if 0
       for(auto const& idii : *IDII_N)
       {
        if(idii.Type == IDIT_SWITCH)
        {
	 const uint32 cur = BitsExtract(&PortData[n][0], idii.BitOffset, idii.BitSize);
         const uint32 prev = BitsExtract(&PrevPortData[n][0], idii.BitOffset, idii.BitSize);
         const uint32 delta = cur - prev;

	 printf("%d\n", delta);

	 // We mustn't modify PortData with this filter, only outgoing_buffer(because we can load state in the middle of this function,
	 // which will load new port data that doesn't have this filter applied, and things go boom-boom)!
	 BitsIntract(&outgoing_buffer[wpos], idii.BitOffset, idii.BitSize, delta);
        }
       }
#endif

#if 0
    if(LocalPlayersMask & (1 << x))
    {
     for(unsigned n = 0; n <= x; n++)
     {
      auto const* IDII_N = &MDFNGameInfo->PortInfo[n].DeviceInfo[PortDevIdx[n]].IDII;
      auto const* IDII_X = &MDFNGameInfo->PortInfo[x].DeviceInfo[PortDevIdx[x]].IDII;

      if(!Taken[n] && IDII_N == IDII_X)
      {
       memcpy(outgoing_buffer + wpos, PortData[n], PortLen[n]);
       Taken[n] = true;
       wpos += PortLen[n];
       break;
      }
     }
    }
#endif

void Netplay_Update(const uint32 PortDevIdx[], uint8* const PortData[], const uint32 PortLen[])
{
 const unsigned NumPorts = MDFNGameInfo->PortInfo.size();

 try
 {
  if(!Connection)
   return;

  if(!MDFNnetplay)
  {
   try
   {
    if(!Connection->Established())
     return;
   }
   catch(...)
   {
    Connection.reset(nullptr);
    throw;
   }

   NetplayStart(PortDevIdx, PortLen);
  }
  //
  //
  //
  for(unsigned x = 0; x < NumPorts; x++)
  {
   if(!PortLen[x])
    continue;

   memcpy(PreNPPortDataPortData[x].data(), PortData[x], PortLen[x]);
  }

  if(Joined)
  {
   outgoing_buffer[0] = 0; 	// Not a command

   for(unsigned x = 0, wpos = 1; x < NumPorts; x++)
   {
    if(!PortLen[x])
     continue;

    auto n = PortVtoLVMap[x];
    if(n != 0xFF)
    {
     memcpy(&outgoing_buffer[wpos], PortData[n], PortLen[n]);
     wpos += PortLen[n];
    }
   }
   SendData(&outgoing_buffer[0], 1 + LocalInputStateSize);
  }
  //
  //
  //
  uint8 cmd;
  uint32 cmd_raw_len;

  do
  {
   RecvData(&incoming_buffer[0], TotalInputStateSize + 1);

   cmd = incoming_buffer[TotalInputStateSize];
   cmd_raw_len = MDFN_de32lsb(&incoming_buffer[0]);

   if(cmd != 0)
    ProcessCommand(cmd, cmd_raw_len, PortDevIdx, PortData, PortLen, NumPorts);
  } while(cmd != 0);

  if(Joined)
   Transfer.initial_roster = false;
  if(Transfer.joining && !Transfer.join_warning)
  {
   const bool sender_left = Transfer.rejoin_delay && !--Transfer.rejoin_delay;
   if(sender_left || Time::MonoMS() - Transfer.join_time >= InitialStateTimeoutMS)
   {
    RetryInitialState(sender_left);
    if(!MDFNnetplay)
     return;
   }
  }
  if(Transfer.replacement_delay && !--Transfer.replacement_delay)
  {
   Transfer.StopWatching();
   Transfer.requested = true;
   Transfer.pce_sender = StateTransfer::Sender::Local;
  }

  // Drain all commands for this frame first: another LOADSTATE in the
  // same server tick already supersedes both packets. Use the automatic
  // compression hint so peers never treat our correction as a manual F7.
  if(Transfer.newer && Transfer.echoes.empty())
  {
   auto state = std::move(Transfer.newer);
   SendStatePacket(CompressState(*state, true), StateKind::Correction);
  }

  if(Transfer.pending_frames)
   Transfer.pending_frames--;
  if(Transfer.recent_join_state)
   Transfer.recent_join_state--;
  if(Transfer.watching && !--Transfer.watching)
   Transfer.StopWatching();
  if(!Transfer.joining && !Transfer.watching && !Transfer.join_commands.empty() &&
     (!Transfer.retry_delay || !--Transfer.retry_delay))
  {
   // One retry through the server, never a local-only reset. A second
   // LOADSTATE or a replacement command in this tick cancels the retry.
   for(const auto& e : Transfer.join_commands)
   {
    if(e.cmd == MDFNNPCMD_SET_MEDIA)
     SendCommand(e.cmd, sizeof(e.media), e.media);
    else
     SendCommand(e.cmd, 0);
    Transfer.WaitForCommand(e.cmd, e.media);
   }
   Transfer.join_commands.clear();
  }

  // A command sent by this host before the request is already on its way
  // back. Taking a snapshot now would undo it on all clients, including us.
  if(Transfer.requested && !Transfer.pending_frames)
  {
   Transfer.requested = false;
   if(!Transfer.joining && Transfer.echoes.empty())
   {
    const unsigned delay = CDStartupDelay();
    if(Transfer.pce_frames || delay)
     Transfer.pce_frames = std::max(1U, delay);
    else
     SendState();
   }
  }

  // Don't rewind a game that never touches Arcade Card RAM. If the game
  // does use it, include the actual contents once, after draining commands.
  const bool sync_memory = Transfer.memory == StateMemory::NeedsSync;
  if(sync_memory && !Transfer.pce_frames && !Transfer.pending_frames && !Transfer.joining &&
     !Transfer.watching && Transfer.echoes.empty() && Transfer.join_commands.empty() && PlayersList.size() > 1)
   Transfer.SchedulePCEState(std::max(1U, CDStartupDelay()));

  // A reset just received from the server cannot be echoed back in this
  // tick. Snapshot the power-on machine before the first instruction, or
  // the actual result of a LOADSTATE ordered after reset in this tick.
  // An intervening first-frame CD state still needs the deferred path.
  if((Transfer.pce_reset || sync_memory) && Transfer.pce_frames &&
     Transfer.PrimaryPCESender() && CDStartupDelay() != 1 &&
     PlayersList.size() > 1 && !Transfer.joining && !Transfer.watching &&
     Transfer.echoes.empty() && Transfer.join_commands.empty())
  {
   Transfer.pce_frames = 0;
   SendState();
  }

  //
  // Update local port data buffers with data received.
  //
  for(unsigned x = 0, rpos = 0; x < NumPorts; x++)
  {
   if(!PortLen[x])
    continue;

   memcpy(PortData[x], PaddingOnlyPort[x] ? PreNPPortDataPortData[x].data() : &incoming_buffer[rpos], PortLen[x]);
   rpos += PortLen[x];
  }
 }
 catch(const InitialStateStalled&)
 {
  // Discard the incomplete frame together with this connection. No state
  // is applied until the complete payload has been read and decompressed.
  RetryInitialState(false);
 }
 catch(std::exception &e)
 {
  NetError("%s", e.what());
 }
}

void Netplay_PostProcess(const uint32 PortDevIdx[], uint8* const PortData[], const uint32 PortLen[])
{
 const unsigned NumPorts = MDFNGameInfo->PortInfo.size();

 Transfer.pce_reset = false;
 if(Transfer.pce_frames && !--Transfer.pce_frames && PlayersList.size() > 1 &&
    !Transfer.joining && !Transfer.watching && Transfer.echoes.empty())
 {
  try
  {
   SendState();
  }
  catch(std::exception& e)
  {
   NetError("%s", e.what());
   return;
  }
 }

 //
 // Make a backup copy of the current port data, then zero the port data(specifically for rumble and status bits).
 //
 for(unsigned x = 0; x < NumPorts; x++)
 {
  if(!PortLen[x] || PaddingOnlyPort[x])
   continue;

  assert(PostEmulatePortData[x].size() == PortLen[x]);
  assert(PreNPPortDataPortData[x].size() == PortLen[x]);

  memcpy(PostEmulatePortData[x].data(), PortData[x], PortLen[x]);
  memset(PortData[x], 0, PortLen[x]);
 }

 //
 // Remap rumble and status(along with other data that doesn't matter), and copy switch state bits
 // into the current port data from a backup copy saved BEFORE all netplay shenanigans(including load remote save state),
 // as a kludgey way of keeping switches from getting into a delay/feedback loop and going bonkers.
 //
 for(unsigned x = 0; x < NumPorts; x++)
 {
  if(!PortLen[x] || PaddingOnlyPort[x])
   continue;

  if(PortLVtoVMap[x] != 0xFF)
   memcpy(PortData[x], PostEmulatePortData[PortLVtoVMap[x]].data(), PortLen[x]);

  for(auto const& idii : MDFNGameInfo->PortInfo[x].DeviceInfo[PortDevIdx[x]].IDII)
  {
   switch(idii.Type)
   {
    default:
	break;
    case IDIT_SWITCH:
	{
	 uint32 tmp;

	 tmp = BitsExtract(PreNPPortDataPortData[x].data(), idii.BitOffset, idii.BitSize);
	 BitsIntract(PortData[x], idii.BitOffset, idii.BitSize, tmp);
	}
	break;
   }
  }
 }
}

//
//
//
//

struct CommandEntry
{
 const char *name;
 bool (*func)(const char* arg);
 const char *help_args;
 const char *help_desc;
};

static bool CC_server(const char *arg);
static bool CC_quit(const char *arg);
static bool CC_help(const char *arg);
static bool CC_nick(const char *arg);
static bool CC_ping(const char *arg);
//static bool CC_integrity(const char *arg);
static bool CC_gamekey(const char *arg);
static bool CC_swap(const char *arg);
static bool CC_dupe(const char *arg);
static bool CC_drop(const char *arg);
static bool CC_take(const char *arg);
static bool CC_list(const char *arg);

static CommandEntry ConsoleCommands[]   =
{
 { "/server", CC_server,	gettext_noop("[REMOTE_HOST] [PORT]"), "Connects to REMOTE_HOST(IP address or FQDN), on PORT." },

 { "/connect", CC_server,	NULL, NULL },

 { "/gamekey", CC_gamekey,	gettext_noop("[GAMEKEY]"), gettext_noop("Changes the game key to the specified GAMEKEY.") },

 { "/quit", CC_quit,		gettext_noop("[MESSAGE]"), gettext_noop("Disconnects from the netplay server.") },

 { "/help", CC_help,		"", gettext_noop("Help, I'm drowning in a sea of cliche metaphors!") },

 { "/nick", CC_nick,		gettext_noop("NICKNAME"), gettext_noop("Changes your nickname to the specified NICKNAME.") },

 { "/swap", CC_swap,		gettext_noop("A B"), gettext_noop("Swap/Exchange all instances of controllers A and B(numbered from 1).") },

 { "/dupe", CC_dupe,            gettext_noop("[A] [...]"), gettext_noop("Duplicate and take instances of specified controller(s).") },
 { "/drop", CC_drop,            gettext_noop("[A] [...]"), gettext_noop("Drop all instances of specified controller(s).") },
 { "/take", CC_take,            gettext_noop("[A] [...]"), gettext_noop("Take all instances of specified controller(s).") },

 { "/list", CC_list,		"", "List players in game." },

 { "/ping", CC_ping,		"", "Pings the server." },

 //{ "/integrity", CC_integrity,	"", "Starts netplay integrity check sequence." },

 { NULL, NULL },
};

void MDFNI_NetplayDisconnect(void)
{
 const bool had_connection = Connection != nullptr;
 Connection.reset(nullptr);
 Transfer = StateTransfer();

 if(MDFNnetplay)
 {
  Joined = false;
  MDFNnetplay = 0;
#ifdef WANT_N64_EMU
  if(!strcmp(MDFNGameInfo->shortname, "n64"))
   MDFN_IEN_N64::NetplayEnd();
#endif
  MDFN_FlushGameCheats(1);	/* Don't save netplay cheats. */
  MDFN_LoadGameCheats(0);	/* Reload our original cheats. */
  OurNick.clear();
  PlayersList.clear();
  incoming_buffer.reset(nullptr);
  outgoing_buffer.reset(nullptr);

  NetPrintText(_("*** Disconnected"));
 }
 else if(had_connection)
 {
  NetPrintText(_("*** In-progress connection attempt aborted"));
 }

 MDFND_NetplaySetHints(false, false, 0);
}


void MDFNI_NetplayConnect(void)
{
 MDFNI_NetplayDisconnect();
 //
 //
 try
 {
  std::string remote_host = MDFN_GetSettingS("netplay.host");
  unsigned int remote_port = MDFN_GetSettingUI("netplay.port");

  NetPrintText(_("*** Connecting to %s port %u..."), remote_host.c_str(), remote_port);
  Connection = Net::Connect(remote_host.c_str(), remote_port);
 }
 catch(std::exception &e)
 {
  NetError("%s", e.what());
 }
}

static bool CC_server(const char *arg)
{
 char server[300];
 unsigned int port = 0;

 server[0] = 0;

 switch(trio_sscanf(arg, "%299s %u", server, &port))
 {
  default:
  case 0:
	break;

  case 1:
	MDFNI_SetSetting("netplay.host", server);
	break;

  case 2:
	MDFNI_SetSetting("netplay.host", server);
	MDFNI_SetSettingUI("netplay.port", port);
	break;
 }

 MDFNI_NetplayConnect();

 return(false);
}

static bool CC_gamekey(const char *arg)
{
 MDFNI_SetSetting("netplay.gamekey", arg);

 if(arg[0] == 0)
  NetPrintText(_("** Game key cleared."));
 else
 {
  NetPrintText(_("** Game key changed to: %s"), arg);
 }

 if(MDFNnetplay)
 {
  Transfer.game_key_changed = true;
  NetPrintText(_("** Caution: Changing the game key will not affect the current netplay session."));
 }

 return(true);
}

static bool CC_quit(const char *arg)
{
 if(!MDFNnetplay && !Connection)
 {
  NetPrintText(_("*** Not connected!"));
  return true;
 }

 if(MDFNnetplay)
  MDFNI_NetplayQuit(arg);

 MDFNI_NetplayDisconnect();

 return false;
}

static bool CC_list(const char *arg)
{
 if(MDFNnetplay)
  MDFNI_NetplayList();
 else
 {
  NetPrintText(_("*** Not connected!"));
  return(true);
 }

 return(true);
}

static bool CC_Controller(const char* arg, uint8 cmd)
{
 if(!MDFNnetplay)
 {
  NetPrintText(_("*** Not connected!"));
  return true;
 }

 const auto ports = MDFN_strsplit(arg, " \t\r\n\f\v");
 const bool swap = cmd == MDFNNPCMD_CTRLR_SWAP;
 if(swap && ports.size() != 2)
 {
  NetPrintText(_("*** /swap requires two controller numbers."));
  return true;
 }
 if(ports.empty())
 {
  NetPrintText(_("*** Specify at least one controller number."));
  return true;
 }

 // Protocol 3 uses two zero-based bytes for SWAP and a bit mask for
 // TAKE/DROP/DUPE. Validate the entire command before changing any ports.
 uint32 value = 0;
 for(size_t i = 0; i < ports.size(); i++)
 {
  unsigned error;
  const uint32 port = MDFN_u32fromstr(ports[i].c_str(), 10, &error);
  if(error || !port || port > MDFNGameInfo->PortInfo.size() || port > 16)
  {
   NetPrintText(_("*** Invalid controller number for this system."));
   return true;
  }
  value |= swap ? (port - 1) << (8 * i) : 1U << (port - 1);
 }

 NetplaySendCommand(cmd, value);
 return false;
}

static bool CC_swap(const char* arg)
{
 return CC_Controller(arg, MDFNNPCMD_CTRLR_SWAP);
}

static bool CC_dupe(const char* arg)
{
 return CC_Controller(arg, MDFNNPCMD_CTRLR_DUPE);
}

static bool CC_drop(const char* arg)
{
 return CC_Controller(arg, MDFNNPCMD_CTRLR_DROP);
}

static bool CC_take(const char* arg)
{
 return CC_Controller(arg, MDFNNPCMD_CTRLR_TAKE);
}

static bool CC_ping(const char *arg)
{
 if(MDFNnetplay)
  MDFNI_NetplayPing();
 else
 {
  NetPrintText(_("*** Not connected!"));
  return(true);
 }

 return(false);
}

#if 0
static bool CC_integrity(const char *arg)
{
 if(MDFNnetplay)
  MDFNI_NetplayIntegrity();
 else
 {
  NetPrintText(_("*** Not connected!"));
  return(true);
 }

 return(false);
}
#endif

static bool CC_help(const char *arg)
{
 for(unsigned int x = 0; ConsoleCommands[x].name; x++)
 {
  if(ConsoleCommands[x].help_desc)
  {
   char help_buf[512];
   trio_snprintf(help_buf, 512, "%s %s  -  %s", ConsoleCommands[x].name, _(ConsoleCommands[x].help_args), _(ConsoleCommands[x].help_desc));
   MDFND_NetplayText(help_buf, false);
  }
 }
 return(true);
}

static bool CC_nick(const char *arg)
{
 MDFNI_SetSetting("netplay.nick", arg);

 if(MDFNnetplay)
  MDFNI_NetplayChangeNick(arg);

 return(true);
}

void MDFNI_NetplayLine(const char *text, bool &inputable, bool &viewable)
{
	 inputable = viewable = false;

         for(unsigned int x = 0; ConsoleCommands[x].name; x++)
	 {
          if(!MDFN_strazicmp(ConsoleCommands[x].name, (char*)text, strlen(ConsoleCommands[x].name)) && text[strlen(ConsoleCommands[x].name)] <= 0x20)
          {
	   std::string trim_text(&text[strlen(ConsoleCommands[x].name)]);

	   MDFN_trim(&trim_text);

           inputable = viewable = ConsoleCommands[x].func(trim_text.c_str());

           return;
          }
	 }

         if(text[0] != 0)	// Is non-empty line?
	 {
	  MDFNI_NetplayText(text);
	  viewable = true;
         }
}

}
