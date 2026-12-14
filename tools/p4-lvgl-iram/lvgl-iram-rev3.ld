/* HomeTiles, ESP32-P4 revision 3: the list of lvgl-iram.ld (which carries
 * the measurements) for the chips whose internal RAM is one region,
 * sram_seg, instead of sram_low. Both lists must stay equal
 * (tools/tests/devices/test-p4-lvgl-iram.mjs). */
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
  } > sram_seg
}
INSERT AFTER .iram0.text;
