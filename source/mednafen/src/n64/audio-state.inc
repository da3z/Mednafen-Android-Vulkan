/* Mednafen integration overlay; GPL-2.0-or-later.
 * Included in audio_backend_libretro.c by build-core.sh.
 * Libretro's M64P snapshot omits these frontend-facing audio caches.
 * Save them too so an early-boot load renegotiates the same DAC rate.
 * Wire format: u32 rate, binary64 exact rate, u32 frames, 8192 stereo s16.
 * This integration currently targets little-endian Windows x64.
 */
void mednafen_n64_audio_state(void *data, int load)
{
   unsigned char *p = (unsigned char *)data;
   uint32_t rate = current_sample_rate;
   uint32_t frames = (uint32_t)audio_acc_frames;
   if (load)
   {
      memcpy(&rate, p, 4);
      memcpy(&current_sample_rate_exact, p + 4, 8);
      memcpy(&frames, p + 12, 4);
      current_sample_rate = rate;
      audio_acc_frames = frames <= AUDIO_ACC_FRAMES ? frames : 0;
      memcpy(audio_acc, p + 16, sizeof(audio_acc));
   }
   else
   {
      memcpy(p, &rate, 4);
      memcpy(p + 4, &current_sample_rate_exact, 8);
      memcpy(p + 12, &frames, 4);
      memcpy(p + 16, audio_acc, sizeof(audio_acc));
   }
}
