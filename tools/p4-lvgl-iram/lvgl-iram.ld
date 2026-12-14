/* HomeTiles, every ESP32-P4 build: LVGL code that runs for every object of
 * every draw band is linked into internal RAM instead of flash. Measured
 * b839 on the Guition V2: a Home frame of 120 ms fetched 12,000 code lines
 * from flash (about 2.4 us each) with a third of the instruction fetches
 * missing the 16 KB cache. b840 placed the S3 list (44 KB): frames 8 %
 * faster, but internal RAM fell to 14 KB during a camera stream. The files
 * below are the per-object walk only, about 24 KB.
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
    *lv_obj_style.c.o(.text .text.*)
    *:lv_obj_style.c.o(.text .text.*)
    *lv_style.c.o(.text .text.*)
    *:lv_style.c.o(.text .text.*)
    *lv_obj_draw.c.o(.text .text.*)
    *:lv_obj_draw.c.o(.text .text.*)
    *lv_refr.c.o(.text .text.*)
    *:lv_refr.c.o(.text .text.*)
    *lv_area.c.o(.text .text.*)
    *:lv_area.c.o(.text .text.*)
    *lv_draw.c.o(.text .text.*)
    *:lv_draw.c.o(.text .text.*)
    *lv_obj_event.c.o(.text .text.*)
    *:lv_obj_event.c.o(.text .text.*)
    *lv_event.c.o(.text .text.*)
    *:lv_event.c.o(.text .text.*)
    . = ALIGN(4);
    _hometiles_lvgl_iram_end = ABSOLUTE(.);
  } > sram_low
}
INSERT AFTER .iram0.text;
