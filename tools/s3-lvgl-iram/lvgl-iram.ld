/* HomeTiles, every ESP32-S3 build: LVGL code that runs for every object of
 * every draw band is linked into internal RAM instead of flash. Measured
 * b716: a Weather popup frame of 234 ms fetched code from flash 110,000
 * times through the 16 KB instruction cache. The files below are about
 * 40 KB of code; that much internal heap is gone.
 * Passed to the linker by tools/build-firmware-local.ps1 and the release
 * workflow (.github/workflows/firmware.yml, -T). */
SECTIONS
{
  .iram0.hometiles_lvgl :
  {
    . = ALIGN(4);
    _hometiles_lvgl_iram_start = ABSOLUTE(.);
    *lv_obj_style.c.o(.literal .literal.* .text .text.*)
    *:lv_obj_style.c.o(.literal .literal.* .text .text.*)
    *lv_obj_style_gen.c.o(.literal .literal.* .text .text.*)
    *:lv_obj_style_gen.c.o(.literal .literal.* .text .text.*)
    *lv_style.c.o(.literal .literal.* .text .text.*)
    *:lv_style.c.o(.literal .literal.* .text .text.*)
    *lv_obj_draw.c.o(.literal .literal.* .text .text.*)
    *:lv_obj_draw.c.o(.literal .literal.* .text .text.*)
    *lv_refr.c.o(.literal .literal.* .text .text.*)
    *:lv_refr.c.o(.literal .literal.* .text .text.*)
    *lv_area.c.o(.literal .literal.* .text .text.*)
    *:lv_area.c.o(.literal .literal.* .text .text.*)
    *lv_draw.c.o(.literal .literal.* .text .text.*)
    *:lv_draw.c.o(.literal .literal.* .text .text.*)
    *lv_draw_label.c.o(.literal .literal.* .text .text.*)
    *:lv_draw_label.c.o(.literal .literal.* .text .text.*)
    *lv_text.c.o(.literal .literal.* .text .text.*)
    *:lv_text.c.o(.literal .literal.* .text .text.*)
    *lv_font.c.o(.literal .literal.* .text .text.*)
    *:lv_font.c.o(.literal .literal.* .text .text.*)
    *lv_font_fmt_txt.c.o(.literal .literal.* .text .text.*)
    *:lv_font_fmt_txt.c.o(.literal .literal.* .text .text.*)
    *lv_draw_rect.c.o(.literal .literal.* .text .text.*)
    *:lv_draw_rect.c.o(.literal .literal.* .text .text.*)
    *lv_draw_sw.c.o(.literal .literal.* .text .text.*)
    *:lv_draw_sw.c.o(.literal .literal.* .text .text.*)
    *lv_draw_sw_fill.c.o(.literal .literal.* .text .text.*)
    *:lv_draw_sw_fill.c.o(.literal .literal.* .text .text.*)
    *lv_draw_sw_letter.c.o(.literal .literal.* .text .text.*)
    *:lv_draw_sw_letter.c.o(.literal .literal.* .text .text.*)
    *lv_draw_buf.c.o(.literal .literal.* .text .text.*)
    *:lv_draw_buf.c.o(.literal .literal.* .text .text.*)
    *lv_tlsf.c.o(.literal .literal.* .text .text.*)
    *:lv_tlsf.c.o(.literal .literal.* .text .text.*)
    *lv_obj_event.c.o(.literal .literal.* .text .text.*)
    *:lv_obj_event.c.o(.literal .literal.* .text .text.*)
    *lv_event.c.o(.literal .literal.* .text .text.*)
    *:lv_event.c.o(.literal .literal.* .text .text.*)
    *lv_ll.c.o(.literal .literal.* .text .text.*)
    *:lv_ll.c.o(.literal .literal.* .text .text.*)
    *glyph_cache.c.o(.literal .literal.* .text .text.*)
    . = ALIGN(4);
    _hometiles_lvgl_iram_end = ABSOLUTE(.);
  } > iram0_0_seg
}
INSERT AFTER .iram0.text;
