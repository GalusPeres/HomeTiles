/* HomeTiles, every ESP32-P4 build: LVGL code that runs for every object of
 * every draw band is linked into internal RAM instead of flash. Measured
 * b839 on the Guition V2: a Home frame of 120 ms fetched 12,000 code lines
 * from flash (about 2.4 us each) with a third of the instruction fetches
 * missing the 16 KB cache. b840 placed the S3 list (44 KB): frames 8 %
 * faster (7,500 code lines), but internal RAM fell to 14 KB during a camera
 * stream. b841 kept the per-object walk (24 KB): 10,780 lines, no faster
 * than b839. The files below are the other half, text and pixel code
 * (21 KB), which carried the gain.
 * The section sits before .iram0.text_end, so _iram_text_end (the PMP
 * boundary of executable RAM) and the start of the data behind it follow.
 * The region is named directly (sram_low, chips before revision 3): this
 * script is read before memory.ld, where iram_text_seg is only an alias.
 * Passed to the linker by tools/build-firmware-local.ps1 (-T). */
SECTIONS
{
  .iram0.hometiles_lvgl :
  {
    . = ALIGN(4);
    _hometiles_lvgl_iram_start = ABSOLUTE(.);
    *lv_obj_style_gen.c.o(.text .text.*)
    *:lv_obj_style_gen.c.o(.text .text.*)
    *lv_draw_label.c.o(.text .text.*)
    *:lv_draw_label.c.o(.text .text.*)
    *lv_text.c.o(.text .text.*)
    *:lv_text.c.o(.text .text.*)
    *lv_font.c.o(.text .text.*)
    *:lv_font.c.o(.text .text.*)
    *lv_font_fmt_txt.c.o(.text .text.*)
    *:lv_font_fmt_txt.c.o(.text .text.*)
    *lv_draw_rect.c.o(.text .text.*)
    *:lv_draw_rect.c.o(.text .text.*)
    *lv_draw_sw.c.o(.text .text.*)
    *:lv_draw_sw.c.o(.text .text.*)
    *lv_draw_sw_fill.c.o(.text .text.*)
    *:lv_draw_sw_fill.c.o(.text .text.*)
    *lv_draw_sw_letter.c.o(.text .text.*)
    *:lv_draw_sw_letter.c.o(.text .text.*)
    *lv_draw_buf.c.o(.text .text.*)
    *:lv_draw_buf.c.o(.text .text.*)
    *lv_tlsf.c.o(.text .text.*)
    *:lv_tlsf.c.o(.text .text.*)
    *lv_ll.c.o(.text .text.*)
    *:lv_ll.c.o(.text .text.*)
    *glyph_cache.c.o(.text .text.*)
    *:glyph_cache.c.o(.text .text.*)
    . = ALIGN(4);
    _hometiles_lvgl_iram_end = ABSOLUTE(.);
  } > sram_low
}
INSERT AFTER .iram0.text;
