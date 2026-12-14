/* HomeTiles, every ESP32-P4 build: LVGL code that runs for every object of
 * every draw band is linked into internal RAM instead of flash. Measured
 * b839 on the Guition V2: a Home frame of 120 ms fetched 12,000 code lines
 * from flash (about 2.4 us each) with a third of the instruction fetches
 * missing the 16 KB cache. b840 placed the S3 list (44 KB): frames 8 %
 * faster (7,500 code lines), but internal RAM fell to 14 KB during a camera
 * stream. b841 kept the per-object walk (24 KB): 10,780 lines, no faster
 * than b839. b842 took the other half, text and pixel code (21 KB), which
 * carried the gain, but left the largest free DMA block at 23-24 KB (85 KB
 * on b839), on the limit of the page cache. The files below are its text
 * and pixel fill part (10 KB).
 * The section sits before .iram0.text_end, so _iram_text_end (the PMP
 * boundary of executable RAM) and the start of the data behind it follow.
 * The region is named directly (sram_low, chips before revision 3): this
 * script is read before memory.ld, where iram_text_seg is only an alias.
 * Passed to the linker by tools/build-firmware-local.ps1 and the release
 * workflow (-T). lvgl-iram-rev3.ld holds the same list for revision 3. */
SECTIONS
{
  .iram0.hometiles_lvgl :
  {
    . = ALIGN(4);
    _hometiles_lvgl_iram_start = ABSOLUTE(.);
    *lv_draw_label.c.o(.text .text.*)
    *:lv_draw_label.c.o(.text .text.*)
    *lv_text.c.o(.text .text.*)
    *:lv_text.c.o(.text .text.*)
    *lv_font.c.o(.text .text.*)
    *:lv_font.c.o(.text .text.*)
    *lv_font_fmt_txt.c.o(.text .text.*)
    *:lv_font_fmt_txt.c.o(.text .text.*)
    *lv_draw_sw_fill.c.o(.text .text.*)
    *:lv_draw_sw_fill.c.o(.text .text.*)
    *lv_draw_sw_letter.c.o(.text .text.*)
    *:lv_draw_sw_letter.c.o(.text .text.*)
    *glyph_cache.c.o(.text .text.*)
    *:glyph_cache.c.o(.text .text.*)
    . = ALIGN(4);
    _hometiles_lvgl_iram_end = ABSOLUTE(.);
  } > sram_low
}
INSERT AFTER .iram0.text;
/* A region name this chip does not have is not a link error: the section
 * lands at address 0 (Tab5 b847 with the revision 3 list). Fail instead. */
ASSERT(_hometiles_lvgl_iram_start >= 0x4FF00000 && _hometiles_lvgl_iram_end > _hometiles_lvgl_iram_start,
       "HomeTiles: the LVGL RAM code list is not in internal RAM (wrong script for this P4 revision)")
