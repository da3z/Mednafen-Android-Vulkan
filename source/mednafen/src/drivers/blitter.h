// Mednafen - Multi-system Emulator.  GPL-2.0-or-later.
#ifndef MDFN_DRIVERS_BLITTER_H
#define MDFN_DRIVERS_BLITTER_H

enum ShaderType
{
 SHADER_NONE = 0,
 SHADER_SCALE2X,
 SHADER_SABR,
 SHADER_AUTOIP,
 SHADER_AUTOIPSHARPER,
 SHADER_IPSHARPER,
 SHADER_IPXNOTY,
 SHADER_IPXNOTYSHARPER,
 SHADER_IPYNOTX,
 SHADER_IPYNOTXSHARPER,
 SHADER_GOAT,
};

struct ShaderParams
{
 float goat_hdiv;
 float goat_vdiv;
 float goat_tp;
 enum
 {
  GOAT_MASKPAT_BORG = 0,
  GOAT_MASKPAT_GOATRON,
  GOAT_MASKPAT_GOATRONPRIME,
  GOAT_MASKPAT_SLENDERMAN,
 };
 unsigned goat_pat;
 bool goat_slen;
 bool goat_fprog;
};

// All calls are on the video thread. A frame may have many strips of different
// widths, followed by a scaled snapshot and zero or more OSD layers. Source
// storage (in particular the result of a software scaler) expires on return.
class VideoBlitter
{
 public:
 virtual ~VideoBlitter() = default;
 virtual void SetViewport(int width, int height) = 0;
 virtual void BeginFrame(bool clear) = 0;
 virtual void Blit(const MDFN_Surface* src, const MDFN_Rect* rect, const MDFN_Rect* dest, const MDFN_Rect* original, int field, int ip, int rotation) = 0;
 virtual void BlitOSD(const MDFN_Surface* src, const MDFN_Rect* rect, const MDFN_Rect* dest, bool alpha) = 0;
 virtual void ReadPixels(MDFN_Surface* surface, const MDFN_Rect* rect) = 0;
 // False if presentation was deferred (e.g. an out-of-date swapchain).
 virtual bool Present(SDL_Window* window) = 0;
};

#endif
