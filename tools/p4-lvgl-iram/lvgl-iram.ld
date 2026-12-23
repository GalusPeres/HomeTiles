/* HomeTiles, every ESP32-P4 build: LVGL functions that are fetched from flash
 * again and again are linked into internal RAM. Measured b839 on the Guition
 * V2: a Home frame of 120 ms fetched 12,000 code lines from flash (about
 * 2.4 us each) with a third of the instruction fetches missing the 16 KB
 * cache. b840 placed the S3 list of that time (whole files, 44 KB): frames 8 %
 * faster (7,500 code lines), but internal RAM fell to 14 KB during a camera
 * stream; 21 KB left the largest free DMA block on the limit of the page
 * cache. So 10 KB it is: b844 held the text and pixel fill files.
 * The functions below take the same 10 KB, chosen 2026-12-23 by the lines
 * fetched from flash per byte: the firmware as a Linux panel (1280x800) under
 * callgrind with the P4's caches, pages, popups and page turns. They take
 * 29 % of all code fetched from flash, the files took 14 %; chosen from one
 * half of the steps they do as well on the other half.
 * A static function keeps its name with a suffix (.isra.0), hence name.*.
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
    *glyph_cache.c.o(
      .text.glyph_cache_bitmap .text.glyph_cache_bitmap.*
      .text.glyph_cache_dsc .text.glyph_cache_dsc.*)
    *lv_area.c.o(
      .text.lv_area_get_height .text.lv_area_get_height.*
      .text.lv_area_get_width .text.lv_area_get_width.*
      .text.lv_area_increase .text.lv_area_increase.*
      .text.lv_area_is_out .text.lv_area_is_out.*
      .text.lv_area_set .text.lv_area_set.*
      .text.lv_point_set .text.lv_point_set.*)
    *lv_array.c.o(
      .text.lv_array_at .text.lv_array_at.*)
    *lv_bin_decoder.c.o(
      .text.get_decoder_data .text.get_decoder_data.*
      .text.lv_bin_decoder_close .text.lv_bin_decoder_close.*)
    *lv_cache.c.o(
      .text.lv_cache_acquire .text.lv_cache_acquire.*
      .text.lv_cache_is_enabled .text.lv_cache_is_enabled.*)
    *lv_chart.c.o(
      .text.lv_chart_get_point_count .text.lv_chart_get_point_count.*)
    *lv_color.c.o(
      .text.lv_color32_make .text.lv_color32_make.*
      .text.lv_color_black .text.lv_color_black.*
      .text.lv_color_format_get_size .text.lv_color_format_get_size.*
      .text.lv_color_hex .text.lv_color_hex.*
      .text.lv_color_make .text.lv_color_make.*
      .text.lv_color_to_u16 .text.lv_color_to_u16.*
      .text.lv_color_white .text.lv_color_white.*)
    *lv_display.c.o(
      .text.lv_display_flush_is_last .text.lv_display_flush_is_last.*
      .text.lv_display_flush_ready .text.lv_display_flush_ready.*
      .text.lv_display_get_color_format .text.lv_display_get_color_format.*
      .text.lv_display_get_default .text.lv_display_get_default.*
      .text.lv_display_get_layer_sys .text.lv_display_get_layer_sys.*
      .text.lv_display_get_screen_active .text.lv_display_get_screen_active.*
      .text.lv_display_send_event .text.lv_display_send_event.*)
    *lv_draw.c.o(
      .text.lv_draw_layer_go_to_xy .text.lv_draw_layer_go_to_xy.*
      .text.lv_draw_task_get_draw_dsc .text.lv_draw_task_get_draw_dsc.*)
    *lv_draw_buf.c.o(
      .text._calculate_draw_buf_size .text._calculate_draw_buf_size.*
      .text.buf_align .text.buf_align.*
      .text.lv_draw_buf_align .text.lv_draw_buf_align.*
      .text.lv_draw_buf_align_ex .text.lv_draw_buf_align_ex.*
      .text.lv_draw_buf_create_ex .text.lv_draw_buf_create_ex.*
      .text.lv_draw_buf_destroy .text.lv_draw_buf_destroy.*
      .text.lv_draw_buf_from_image .text.lv_draw_buf_from_image.*
      .text.lv_draw_buf_goto_xy .text.lv_draw_buf_goto_xy.*
      .text.lv_draw_buf_init .text.lv_draw_buf_init.*
      .text.lv_draw_buf_reshape .text.lv_draw_buf_reshape.*
      .text.lv_draw_buf_width_to_stride .text.lv_draw_buf_width_to_stride.*
      .text.width_to_stride .text.width_to_stride.*)
    *lv_draw_image.c.o(
      .text.lv_image_src_get_type .text.lv_image_src_get_type.*)
    *lv_draw_label.c.o(
      .text.lv_draw_glyph_dsc_init .text.lv_draw_glyph_dsc_init.*
      .text.lv_draw_label_iterate_characters .text.lv_draw_label_iterate_characters.*
      .text.lv_draw_task_get_label_dsc .text.lv_draw_task_get_label_dsc.*
      .text.lv_draw_unit_draw_letter_internal .text.lv_draw_unit_draw_letter_internal.*
      .text.lv_text_is_marker .text.lv_text_is_marker.*)
    *lv_draw_rect.c.o(
      .text.lv_draw_fill_dsc_init .text.lv_draw_fill_dsc_init.*)
    *lv_draw_sw.c.o(
      .text.evaluate .text.evaluate.*
      .text.lv_draw_sw_get_blend_handler .text.lv_draw_sw_get_blend_handler.*)
    *lv_draw_sw_img.c.o(
      .text.lv_draw_sw_image .text.lv_draw_sw_image.*)
    *lv_draw_sw_letter.c.o(
      .text.lv_draw_sw_label .text.lv_draw_sw_label.*)
    *lv_draw_sw_mask.c.o(
      .text.lv_draw_sw_mask_free_param .text.lv_draw_sw_mask_free_param.*
      .text.lv_memzero .text.lv_memzero.*)
    *lv_event.c.o(
      .text.cleanup_event_list .text.cleanup_event_list.*
      .text.lv_event_get_code .text.lv_event_get_code.*
      .text.lv_event_get_count .text.lv_event_get_count.*
      .text.lv_event_get_param .text.lv_event_get_param.*
      .text.lv_event_get_target .text.lv_event_get_target.*
      .text.lv_event_push_and_send .text.lv_event_push_and_send.*
      .text.lv_event_send .text.lv_event_send.*)
    *lv_font.c.o(
      .text.lv_font_get_glyph_bitmap_internal .text.lv_font_get_glyph_bitmap_internal.*
      .text.lv_font_get_glyph_dsc_internal .text.lv_font_get_glyph_dsc_internal.*
      .text.lv_font_get_glyph_width .text.lv_font_get_glyph_width.*
      .text.lv_font_get_glyph_width_internal .text.lv_font_get_glyph_width_internal.*)
    *lv_font_fmt_txt.c.o(
      .text.get_glyph_dsc_id .text.get_glyph_dsc_id.*
      .text.lv_font_get_glyph_dsc_fmt_txt .text.lv_font_get_glyph_dsc_fmt_txt.*)
    *lv_fs.c.o(
      .text.lv_fs_seek .text.lv_fs_seek.*)
    *lv_image_cache.c.o(
      .text.lv_image_cache_is_enabled .text.lv_image_cache_is_enabled.*)
    *lv_image_header_cache.c.o(
      .text.lv_image_header_cache_is_enabled .text.lv_image_header_cache_is_enabled.*)
    *lv_indev.c.o(
      .text.lv_indev_active .text.lv_indev_active.*
      .text.lv_indev_get_next .text.lv_indev_get_next.*)
    *lv_label.c.o(
      .text.lv_label_get_text .text.lv_label_get_text.*
      .text.lv_obj_get_style_text_leading_trim_internal .text.lv_obj_get_style_text_leading_trim_internal.*)
    *lv_ll.c.o(
      .text.lv_ll_get_head .text.lv_ll_get_head.*
      .text.lv_ll_get_next .text.lv_ll_get_next.*)
    *lv_mem.c.o(
      .text.lv_free .text.lv_free.*
      .text.lv_malloc .text.lv_malloc.*
      .text.lv_malloc_zeroed .text.lv_malloc_zeroed.*)
    *lv_mem_core_builtin.c.o(
      .text.lv_free_core .text.lv_free_core.*
      .text.lv_malloc_core .text.lv_malloc_core.*)
    *lv_obj.c.o(
      .text.has_state .text.has_state.*
      .text.lv_obj_get_style_blur_backdrop_internal .text.lv_obj_get_style_blur_backdrop_internal.*
      .text.lv_obj_get_style_radius_internal .text.lv_obj_get_style_radius_internal.*
      .text.lv_obj_get_style_transform_width_internal .text.lv_obj_get_style_transform_width_internal.*
      .text.lv_obj_get_user_data .text.lv_obj_get_user_data.*
      .text.lv_obj_is_event_bubble .text.lv_obj_is_event_bubble.*
      .text.lv_obj_is_event_trickle .text.lv_obj_is_event_trickle.*
      .text.lv_obj_is_hidden .text.lv_obj_is_hidden.*
      .text.lv_obj_is_overflow_visible .text.lv_obj_is_overflow_visible.*
      .text.lv_obj_is_scrollable .text.lv_obj_is_scrollable.*
      .text.lv_obj_is_send_draw_task_events .text.lv_obj_is_send_draw_task_events.*)
    *lv_obj_draw.c.o(
      .text.lv_obj_get_ext_draw_size .text.lv_obj_get_ext_draw_size.*
      .text.lv_obj_get_layer_type .text.lv_obj_get_layer_type.*
      .text.lv_obj_get_style_text_color_filtered_internal .text.lv_obj_get_style_text_color_filtered_internal.*)
    *lv_obj_event.c.o(
      .text.lv_event_get_draw_task .text.lv_event_get_draw_task.*
      .text.lv_event_get_layer .text.lv_event_get_layer.*
      .text.lv_obj_send_event .text.lv_obj_send_event.*)
    *lv_obj_pos.c.o(
      .text.lv_obj_get_coords .text.lv_obj_get_coords.*
      .text.lv_obj_get_height .text.lv_obj_get_height.*
      .text.lv_obj_get_self_width .text.lv_obj_get_self_width.*
      .text.lv_obj_get_width .text.lv_obj_get_width.*)
    *lv_obj_scroll.c.o(
      .text.lv_obj_get_scroll_top .text.lv_obj_get_scroll_top.*
      .text.lv_obj_get_scroll_y .text.lv_obj_get_scroll_y.*
      .text.lv_obj_get_scrollbar_mode .text.lv_obj_get_scrollbar_mode.*)
    *lv_obj_style.c.o(
      .text.lv_obj_get_style_prop .text.lv_obj_get_style_prop.*
      .text.lv_obj_remove_style .text.lv_obj_remove_style.*
      .text.lv_style_get_prop_internal .text.lv_style_get_prop_internal.*)
    *lv_obj_style_gen.c.o(
      .text.lv_obj_get_style_bg_color .text.lv_obj_get_style_bg_color.*
      .text.lv_obj_get_style_border_width .text.lv_obj_get_style_border_width.*
      .text.lv_obj_get_style_pad_left .text.lv_obj_get_style_pad_left.*
      .text.lv_obj_get_style_pad_top .text.lv_obj_get_style_pad_top.*
      .text.lv_obj_get_style_radius .text.lv_obj_get_style_radius.*
      .text.lv_obj_get_style_text_color .text.lv_obj_get_style_text_color.*
      .text.lv_obj_get_style_transform_scale_x .text.lv_obj_get_style_transform_scale_x.*)
    *lv_obj_tree.c.o(
      .text.lv_obj_get_child_count .text.lv_obj_get_child_count.*
      .text.lv_obj_get_parent .text.lv_obj_get_parent.*)
    *lv_os.c.o(
      .text.lv_lock .text.lv_lock.*
      .text.lv_unlock .text.lv_unlock.*)
    *lv_string_builtin.c.o(
      .text.lv_memcmp .text.lv_memcmp.*)
    *lv_text.c.o(
      .text.lv_text_attributes_init .text.lv_text_attributes_init.*
      .text.lv_text_encoded_letter_next_2 .text.lv_text_encoded_letter_next_2.*
      .text.lv_text_get_line_width .text.lv_text_get_line_width.*
      .text.lv_text_get_next_line .text.lv_text_get_next_line.*
      .text.lv_text_is_a_word .text.lv_text_is_a_word.*
      .text.lv_text_utf8_next .text.lv_text_utf8_next.*)
    *lv_tick.c.o(
      .text.lv_tick_get .text.lv_tick_get.*)
    *lv_timer.c.o(
      .text.lv_timer_get_user_data .text.lv_timer_get_user_data.*
      .text.lv_timer_pause .text.lv_timer_pause.*
      .text.lv_timer_resume .text.lv_timer_resume.*)
    *lv_tlsf.c.o(
      .text.adjust_request_size .text.adjust_request_size.*
      .text.block_locate_free .text.block_locate_free.*
      .text.block_merge_next .text.block_merge_next.*
      .text.block_next .text.block_next.*
      .text.block_prepare_used .text.block_prepare_used.*
      .text.block_split .text.block_split.*
      .text.lv_tlsf_block_size .text.lv_tlsf_block_size.*
      .text.lv_tlsf_free .text.lv_tlsf_free.*
      .text.lv_tlsf_malloc .text.lv_tlsf_malloc.*)
    . = ALIGN(4);
    _hometiles_lvgl_iram_end = ABSOLUTE(.);
  } > sram_low
}
INSERT AFTER .iram0.text;
/* A region name this chip does not have is not a link error: the section
 * lands at address 0 (Tab5 b847 with the revision 3 list). Fail instead. */
ASSERT(_hometiles_lvgl_iram_start >= 0x4FF00000 && _hometiles_lvgl_iram_end > _hometiles_lvgl_iram_start,
       "HomeTiles: the LVGL RAM code list is not in internal RAM (wrong script for this P4 revision)")
