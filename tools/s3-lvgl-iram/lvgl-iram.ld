/* HomeTiles, every ESP32-S3 build: LVGL functions that are fetched from flash
 * again and again are linked into internal RAM. Measured b716: a Weather
 * popup frame of 234 ms fetched code from flash 110,000 times through the
 * 16 KB instruction cache. Until v0.9.12b4 whole files stood here, 41 KB, and
 * that much internal heap was gone.
 * The functions below (20 KB) were chosen 2026-12-23 by cache misses per byte:
 * the firmware as a Linux panel (480x480) under callgrind with the S3's
 * caches, pages, popups and page turns. They take 38 % of all code fetches,
 * the whole files took 31 %; chosen from one half of the steps they do as well
 * on the other half. The panel gets 21 KB of internal RAM back
 * (display_manager.cpp kInternalDrawReserveBytes).
 * A static function keeps its name with a suffix ($isra$0), hence name$*.
 * Passed to the linker by tools/build-firmware-local.ps1 and the release
 * workflow (.github/workflows/firmware.yml, -T). */
SECTIONS
{
  .iram0.hometiles_lvgl :
  {
    . = ALIGN(4);
    _hometiles_lvgl_iram_start = ABSOLUTE(.);
    *glyph_cache.c.o(
      .literal.glyph_cache_bitmap .literal.glyph_cache_bitmap$* .text.glyph_cache_bitmap .text.glyph_cache_bitmap$*
      .literal.glyph_cache_dsc .literal.glyph_cache_dsc$* .text.glyph_cache_dsc .text.glyph_cache_dsc$*)
    *lv_area.c.o(
      .literal.lv_area_get_height .literal.lv_area_get_height$* .text.lv_area_get_height .text.lv_area_get_height$*
      .literal.lv_area_get_size .literal.lv_area_get_size$* .text.lv_area_get_size .text.lv_area_get_size$*
      .literal.lv_area_intersect .literal.lv_area_intersect$* .text.lv_area_intersect .text.lv_area_intersect$*
      .literal.lv_area_is_in .literal.lv_area_is_in$* .text.lv_area_is_in .text.lv_area_is_in$*
      .literal.lv_area_is_out .literal.lv_area_is_out$* .text.lv_area_is_out .text.lv_area_is_out$*
      .literal.lv_area_set .literal.lv_area_set$* .text.lv_area_set .text.lv_area_set$*
      .literal.lv_point_set .literal.lv_point_set$* .text.lv_point_set .text.lv_point_set$*)
    *lv_array.c.o(
      .literal.lv_array_at .literal.lv_array_at$* .text.lv_array_at .text.lv_array_at$*)
    *lv_cache.c.o(
      .literal.lv_cache_acquire .literal.lv_cache_acquire$* .text.lv_cache_acquire .text.lv_cache_acquire$*
      .literal.lv_cache_is_enabled .literal.lv_cache_is_enabled$* .text.lv_cache_is_enabled .text.lv_cache_is_enabled$*)
    *lv_color.c.o(
      .literal.lv_color_black .literal.lv_color_black$* .text.lv_color_black .text.lv_color_black$*
      .literal.lv_color_eq .literal.lv_color_eq$* .text.lv_color_eq .text.lv_color_eq$*
      .literal.lv_color_to_u16 .literal.lv_color_to_u16$* .text.lv_color_to_u16 .text.lv_color_to_u16$*
      .literal.lv_color_to_u32 .literal.lv_color_to_u32$* .text.lv_color_to_u32 .text.lv_color_to_u32$*
      .literal.lv_color_white .literal.lv_color_white$* .text.lv_color_white .text.lv_color_white$*)
    *lv_display.c.o(
      .literal.lv_display_flush_is_last .literal.lv_display_flush_is_last$* .text.lv_display_flush_is_last .text.lv_display_flush_is_last$*
      .literal.lv_display_flush_ready .literal.lv_display_flush_ready$* .text.lv_display_flush_ready .text.lv_display_flush_ready$*
      .literal.lv_display_get_color_format .literal.lv_display_get_color_format$* .text.lv_display_get_color_format .text.lv_display_get_color_format$*
      .literal.lv_display_get_default .literal.lv_display_get_default$* .text.lv_display_get_default .text.lv_display_get_default$*
      .literal.lv_display_get_layer_top .literal.lv_display_get_layer_top$* .text.lv_display_get_layer_top .text.lv_display_get_layer_top$*
      .literal.lv_display_get_screen_active .literal.lv_display_get_screen_active$* .text.lv_display_get_screen_active .text.lv_display_get_screen_active$*
      .literal.lv_display_is_invalidation_enabled .literal.lv_display_is_invalidation_enabled$* .text.lv_display_is_invalidation_enabled .text.lv_display_is_invalidation_enabled$*
      .literal.lv_display_send_event .literal.lv_display_send_event$* .text.lv_display_send_event .text.lv_display_send_event$*)
    *lv_draw.c.o(
      .literal.lv_draw_dispatch_layer .literal.lv_draw_dispatch_layer$* .text.lv_draw_dispatch_layer .text.lv_draw_dispatch_layer$*
      .literal.lv_draw_finalize_task_creation .literal.lv_draw_finalize_task_creation$* .text.lv_draw_finalize_task_creation .text.lv_draw_finalize_task_creation$*
      .literal.lv_draw_layer_go_to_xy .literal.lv_draw_layer_go_to_xy$* .text.lv_draw_layer_go_to_xy .text.lv_draw_layer_go_to_xy$*
      .literal.lv_draw_task_get_draw_dsc .literal.lv_draw_task_get_draw_dsc$* .text.lv_draw_task_get_draw_dsc .text.lv_draw_task_get_draw_dsc$*)
    *lv_draw_buf.c.o(
      .literal.lv_draw_buf_align .literal.lv_draw_buf_align$* .text.lv_draw_buf_align .text.lv_draw_buf_align$*
      .literal.lv_draw_buf_create_ex .literal.lv_draw_buf_create_ex$* .text.lv_draw_buf_create_ex .text.lv_draw_buf_create_ex$*
      .literal.lv_draw_buf_destroy .literal.lv_draw_buf_destroy$* .text.lv_draw_buf_destroy .text.lv_draw_buf_destroy$*
      .literal.lv_draw_buf_goto_xy .literal.lv_draw_buf_goto_xy$* .text.lv_draw_buf_goto_xy .text.lv_draw_buf_goto_xy$*
      .literal.lv_draw_buf_init .literal.lv_draw_buf_init$* .text.lv_draw_buf_init .text.lv_draw_buf_init$*
      .literal.lv_draw_buf_reshape .literal.lv_draw_buf_reshape$* .text.lv_draw_buf_reshape .text.lv_draw_buf_reshape$*
      .literal.lv_draw_buf_width_to_stride .literal.lv_draw_buf_width_to_stride$* .text.lv_draw_buf_width_to_stride .text.lv_draw_buf_width_to_stride$*
      .literal.lv_draw_buf_width_to_stride_ex .literal.lv_draw_buf_width_to_stride_ex$* .text.lv_draw_buf_width_to_stride_ex .text.lv_draw_buf_width_to_stride_ex$*
      .literal.width_to_stride .literal.width_to_stride$* .text.width_to_stride .text.width_to_stride$*)
    *lv_draw_image.c.o(
      .literal.lv_image_src_get_type .literal.lv_image_src_get_type$* .text.lv_image_src_get_type .text.lv_image_src_get_type$*)
    *lv_draw_label.c.o(
      .literal.lv_draw_glyph_dsc_init .literal.lv_draw_glyph_dsc_init$* .text.lv_draw_glyph_dsc_init .text.lv_draw_glyph_dsc_init$*
      .literal.lv_draw_label_dsc_init .literal.lv_draw_label_dsc_init$* .text.lv_draw_label_dsc_init .text.lv_draw_label_dsc_init$*
      .literal.lv_draw_label_iterate_characters .literal.lv_draw_label_iterate_characters$* .text.lv_draw_label_iterate_characters .text.lv_draw_label_iterate_characters$*
      .literal.lv_draw_task_get_label_dsc .literal.lv_draw_task_get_label_dsc$* .text.lv_draw_task_get_label_dsc .text.lv_draw_task_get_label_dsc$*
      .literal.lv_draw_unit_draw_letter_internal .literal.lv_draw_unit_draw_letter_internal$* .text.lv_draw_unit_draw_letter_internal .text.lv_draw_unit_draw_letter_internal$*
      .literal.lv_text_is_marker .literal.lv_text_is_marker$* .text.lv_text_is_marker .text.lv_text_is_marker$*)
    *lv_draw_rect.c.o(
      .literal.lv_draw_fill_dsc_init .literal.lv_draw_fill_dsc_init$* .text.lv_draw_fill_dsc_init .text.lv_draw_fill_dsc_init$*
      .literal.lv_draw_rect .literal.lv_draw_rect$* .text.lv_draw_rect .text.lv_draw_rect$*)
    *lv_draw_sw.c.o(
      .literal.evaluate .literal.evaluate$* .text.evaluate .text.evaluate$*
      .literal.lv_draw_sw_get_blend_handler .literal.lv_draw_sw_get_blend_handler$* .text.lv_draw_sw_get_blend_handler .text.lv_draw_sw_get_blend_handler$*)
    *lv_draw_sw_letter.c.o(
      .literal.lv_draw_sw_label .literal.lv_draw_sw_label$* .text.lv_draw_sw_label .text.lv_draw_sw_label$*)
    *lv_draw_sw_mask.c.o(
      .literal.lv_draw_sw_mask_free_param .literal.lv_draw_sw_mask_free_param$* .text.lv_draw_sw_mask_free_param .text.lv_draw_sw_mask_free_param$*)
    *lv_event.c.o(
      .literal.cleanup_event_list .literal.cleanup_event_list$* .text.cleanup_event_list .text.cleanup_event_list$*
      .literal.lv_event_get_code .literal.lv_event_get_code$* .text.lv_event_get_code .text.lv_event_get_code$*
      .literal.lv_event_get_count .literal.lv_event_get_count$* .text.lv_event_get_count .text.lv_event_get_count$*
      .literal.lv_event_get_param .literal.lv_event_get_param$* .text.lv_event_get_param .text.lv_event_get_param$*
      .literal.lv_event_get_user_data .literal.lv_event_get_user_data$* .text.lv_event_get_user_data .text.lv_event_get_user_data$*
      .literal.lv_event_pop .literal.lv_event_pop$* .text.lv_event_pop .text.lv_event_pop$*
      .literal.lv_event_push_and_send .literal.lv_event_push_and_send$* .text.lv_event_push_and_send .text.lv_event_push_and_send$*
      .literal.lv_event_send .literal.lv_event_send$* .text.lv_event_send .text.lv_event_send$*)
    *lv_flex.c.o(
      .literal.lv_obj_get_style_space_left_internal .literal.lv_obj_get_style_space_left_internal$* .text.lv_obj_get_style_space_left_internal .text.lv_obj_get_style_space_left_internal$*
      .literal.lv_obj_get_style_space_top_internal .literal.lv_obj_get_style_space_top_internal$* .text.lv_obj_get_style_space_top_internal .text.lv_obj_get_style_space_top_internal$*)
    *lv_font.c.o(
      .literal.lv_font_get_glyph_bitmap_internal .literal.lv_font_get_glyph_bitmap_internal$* .text.lv_font_get_glyph_bitmap_internal .text.lv_font_get_glyph_bitmap_internal$*
      .literal.lv_font_get_glyph_dsc_internal .literal.lv_font_get_glyph_dsc_internal$* .text.lv_font_get_glyph_dsc_internal .text.lv_font_get_glyph_dsc_internal$*
      .literal.lv_font_get_glyph_width .literal.lv_font_get_glyph_width$* .text.lv_font_get_glyph_width .text.lv_font_get_glyph_width$*
      .literal.lv_font_get_glyph_width_internal .literal.lv_font_get_glyph_width_internal$* .text.lv_font_get_glyph_width_internal .text.lv_font_get_glyph_width_internal$*
      .literal.lv_font_glyph_release_draw_data_internal .literal.lv_font_glyph_release_draw_data_internal$* .text.lv_font_glyph_release_draw_data_internal .text.lv_font_glyph_release_draw_data_internal$*)
    *lv_font_fmt_txt.c.o(
      .literal.get_glyph_dsc_id .literal.get_glyph_dsc_id$* .text.get_glyph_dsc_id .text.get_glyph_dsc_id$*
      .literal.lv_font_get_glyph_dsc_fmt_txt .literal.lv_font_get_glyph_dsc_fmt_txt$* .text.lv_font_get_glyph_dsc_fmt_txt .text.lv_font_get_glyph_dsc_fmt_txt$*)
    *lv_image_decoder.c.o(
      .literal.lv_image_decoder_close .literal.lv_image_decoder_close$* .text.lv_image_decoder_close .text.lv_image_decoder_close$*)
    *lv_indev.c.o(
      .literal.lv_indev_active .literal.lv_indev_active$* .text.lv_indev_active .text.lv_indev_active$*
      .literal.lv_indev_get_next .literal.lv_indev_get_next$* .text.lv_indev_get_next .text.lv_indev_get_next$*)
    *lv_label.c.o(
      .literal.lv_label_event .literal.lv_label_event$* .text.lv_label_event .text.lv_label_event$*
      .literal.lv_label_get_text .literal.lv_label_get_text$* .text.lv_label_get_text .text.lv_label_get_text$*
      .literal.lv_obj_get_style_text_leading_trim_internal .literal.lv_obj_get_style_text_leading_trim_internal$* .text.lv_obj_get_style_text_leading_trim_internal .text.lv_obj_get_style_text_leading_trim_internal$*)
    *lv_ll.c.o(
      .literal.lv_ll_get_head .literal.lv_ll_get_head$* .text.lv_ll_get_head .text.lv_ll_get_head$*)
    *lv_mem.c.o(
      .literal.lv_free .literal.lv_free$* .text.lv_free .text.lv_free$*
      .literal.lv_malloc .literal.lv_malloc$* .text.lv_malloc .text.lv_malloc$*
      .literal.lv_malloc_zeroed .literal.lv_malloc_zeroed$* .text.lv_malloc_zeroed .text.lv_malloc_zeroed$*)
    *lv_mem_core_builtin.c.o(
      .literal.lv_free_core .literal.lv_free_core$* .text.lv_free_core .text.lv_free_core$*
      .literal.lv_malloc_core .literal.lv_malloc_core$* .text.lv_malloc_core .text.lv_malloc_core$*
      .literal.lv_realloc_core .literal.lv_realloc_core$* .text.lv_realloc_core .text.lv_realloc_core$*)
    *lv_obj.c.o(
      .literal.lv_obj_draw .literal.lv_obj_draw$* .text.lv_obj_draw .text.lv_obj_draw$*
      .literal.lv_obj_get_style_blur_backdrop_internal .literal.lv_obj_get_style_blur_backdrop_internal$* .text.lv_obj_get_style_blur_backdrop_internal .text.lv_obj_get_style_blur_backdrop_internal$*
      .literal.lv_obj_get_style_radius_internal .literal.lv_obj_get_style_radius_internal$* .text.lv_obj_get_style_radius_internal .text.lv_obj_get_style_radius_internal$*
      .literal.lv_obj_get_style_transform_width_internal .literal.lv_obj_get_style_transform_width_internal$* .text.lv_obj_get_style_transform_width_internal .text.lv_obj_get_style_transform_width_internal$*
      .literal.lv_obj_is_event_bubble .literal.lv_obj_is_event_bubble$* .text.lv_obj_is_event_bubble .text.lv_obj_is_event_bubble$*
      .literal.lv_obj_is_event_trickle .literal.lv_obj_is_event_trickle$* .text.lv_obj_is_event_trickle .text.lv_obj_is_event_trickle$*
      .literal.lv_obj_is_floating .literal.lv_obj_is_floating$* .text.lv_obj_is_floating .text.lv_obj_is_floating$*
      .literal.lv_obj_is_hidden .literal.lv_obj_is_hidden$* .text.lv_obj_is_hidden .text.lv_obj_is_hidden$*
      .literal.lv_obj_is_overflow_visible .literal.lv_obj_is_overflow_visible$* .text.lv_obj_is_overflow_visible .text.lv_obj_is_overflow_visible$*
      .literal.lv_obj_is_scrollable .literal.lv_obj_is_scrollable$* .text.lv_obj_is_scrollable .text.lv_obj_is_scrollable$*
      .literal.lv_obj_is_send_draw_task_events .literal.lv_obj_is_send_draw_task_events$* .text.lv_obj_is_send_draw_task_events .text.lv_obj_is_send_draw_task_events$*)
    *lv_obj_draw.c.o(
      .literal.get_layer_opa .literal.get_layer_opa$* .text.get_layer_opa .text.get_layer_opa$*
      .literal.lv_obj_get_ext_draw_size .literal.lv_obj_get_ext_draw_size$* .text.lv_obj_get_ext_draw_size .text.lv_obj_get_ext_draw_size$*
      .literal.lv_obj_get_layer_type .literal.lv_obj_get_layer_type$* .text.lv_obj_get_layer_type .text.lv_obj_get_layer_type$*
      .literal.lv_obj_get_style_text_color_filtered_internal .literal.lv_obj_get_style_text_color_filtered_internal$* .text.lv_obj_get_style_text_color_filtered_internal .text.lv_obj_get_style_text_color_filtered_internal$*
      .literal.lv_obj_init_draw_blur_dsc .literal.lv_obj_init_draw_blur_dsc$* .text.lv_obj_init_draw_blur_dsc .text.lv_obj_init_draw_blur_dsc$*
      .literal.lv_obj_init_draw_label_dsc .literal.lv_obj_init_draw_label_dsc$* .text.lv_obj_init_draw_label_dsc .text.lv_obj_init_draw_label_dsc$*
      .literal.lv_obj_init_draw_rect_dsc .literal.lv_obj_init_draw_rect_dsc$* .text.lv_obj_init_draw_rect_dsc .text.lv_obj_init_draw_rect_dsc$*
      .literal.normal_apply_layer_recolor .literal.normal_apply_layer_recolor$* .text.normal_apply_layer_recolor .text.normal_apply_layer_recolor$*)
    *lv_obj_event.c.o(
      .literal.event_send_core .literal.event_send_core$* .text.event_send_core .text.event_send_core$*
      .literal.lv_event_get_draw_task .literal.lv_event_get_draw_task$* .text.lv_event_get_draw_task .text.lv_event_get_draw_task$*
      .literal.lv_event_get_layer .literal.lv_event_get_layer$* .text.lv_event_get_layer .text.lv_event_get_layer$*
      .literal.lv_obj_event_base .literal.lv_obj_event_base$* .text.lv_obj_event_base .text.lv_obj_event_base$*
      .literal.lv_obj_send_event .literal.lv_obj_send_event$* .text.lv_obj_send_event .text.lv_obj_send_event$*)
    *lv_obj_pos.c.o(
      .literal.lv_obj_get_content_coords .literal.lv_obj_get_content_coords$* .text.lv_obj_get_content_coords .text.lv_obj_get_content_coords$*
      .literal.lv_obj_get_height .literal.lv_obj_get_height$* .text.lv_obj_get_height .text.lv_obj_get_height$*
      .literal.lv_obj_get_self_height .literal.lv_obj_get_self_height$* .text.lv_obj_get_self_height .text.lv_obj_get_self_height$*
      .literal.lv_obj_get_self_width .literal.lv_obj_get_self_width$* .text.lv_obj_get_self_width .text.lv_obj_get_self_width$*
      .literal.lv_obj_get_style_space_bottom_internal .literal.lv_obj_get_style_space_bottom_internal$* .text.lv_obj_get_style_space_bottom_internal .text.lv_obj_get_style_space_bottom_internal$*
      .literal.lv_obj_get_style_space_left_internal .literal.lv_obj_get_style_space_left_internal$* .text.lv_obj_get_style_space_left_internal .text.lv_obj_get_style_space_left_internal$*
      .literal.lv_obj_get_style_space_right_internal .literal.lv_obj_get_style_space_right_internal$* .text.lv_obj_get_style_space_right_internal .text.lv_obj_get_style_space_right_internal$*
      .literal.lv_obj_get_style_space_top_internal .literal.lv_obj_get_style_space_top_internal$* .text.lv_obj_get_style_space_top_internal .text.lv_obj_get_style_space_top_internal$*
      .literal.lv_obj_get_width .literal.lv_obj_get_width$* .text.lv_obj_get_width .text.lv_obj_get_width$*
      .literal.lv_obj_invalidate .literal.lv_obj_invalidate$* .text.lv_obj_invalidate .text.lv_obj_invalidate$*)
    *lv_obj_scroll.c.o(
      .literal.lv_obj_get_scroll_bottom .literal.lv_obj_get_scroll_bottom$* .text.lv_obj_get_scroll_bottom .text.lv_obj_get_scroll_bottom$*
      .literal.lv_obj_get_scroll_dir .literal.lv_obj_get_scroll_dir$* .text.lv_obj_get_scroll_dir .text.lv_obj_get_scroll_dir$*
      .literal.lv_obj_get_scroll_right .literal.lv_obj_get_scroll_right$* .text.lv_obj_get_scroll_right .text.lv_obj_get_scroll_right$*
      .literal.lv_obj_get_scroll_x .literal.lv_obj_get_scroll_x$* .text.lv_obj_get_scroll_x .text.lv_obj_get_scroll_x$*
      .literal.lv_obj_get_scrollbar_mode .literal.lv_obj_get_scrollbar_mode$* .text.lv_obj_get_scrollbar_mode .text.lv_obj_get_scrollbar_mode$*
      .literal.lv_obj_get_style_space_bottom_internal .literal.lv_obj_get_style_space_bottom_internal$* .text.lv_obj_get_style_space_bottom_internal .text.lv_obj_get_style_space_bottom_internal$*
      .literal.lv_obj_get_style_space_left_internal .literal.lv_obj_get_style_space_left_internal$* .text.lv_obj_get_style_space_left_internal .text.lv_obj_get_style_space_left_internal$*
      .literal.lv_obj_get_style_space_right_internal .literal.lv_obj_get_style_space_right_internal$* .text.lv_obj_get_style_space_right_internal .text.lv_obj_get_style_space_right_internal$*
      .literal.lv_obj_get_style_space_top_internal .literal.lv_obj_get_style_space_top_internal$* .text.lv_obj_get_style_space_top_internal .text.lv_obj_get_style_space_top_internal$*)
    *lv_obj_style.c.o(
      .literal.get_selector_style_prop .literal.get_selector_style_prop$* .text.get_selector_style_prop .text.get_selector_style_prop$*
      .literal.lv_obj_get_local_style_prop .literal.lv_obj_get_local_style_prop$* .text.lv_obj_get_local_style_prop .text.lv_obj_get_local_style_prop$*
      .literal.lv_obj_get_style_prop .literal.lv_obj_get_style_prop$* .text.lv_obj_get_style_prop .text.lv_obj_get_style_prop$*
      .literal.lv_obj_get_style_prop_internal .literal.lv_obj_get_style_prop_internal$* .text.lv_obj_get_style_prop_internal .text.lv_obj_get_style_prop_internal$*
      .literal.lv_obj_style_apply_color_filter_internal .literal.lv_obj_style_apply_color_filter_internal$* .text.lv_obj_style_apply_color_filter_internal .text.lv_obj_style_apply_color_filter_internal$*
      .literal.lv_obj_style_apply_recolor .literal.lv_obj_style_apply_recolor$* .text.lv_obj_style_apply_recolor .text.lv_obj_style_apply_recolor$*
      .literal.lv_style_get_prop_internal .literal.lv_style_get_prop_internal$* .text.lv_style_get_prop_internal .text.lv_style_get_prop_internal$*)
    *lv_obj_style_gen.c.o(
      .literal.lv_obj_get_style_bg_opa .literal.lv_obj_get_style_bg_opa$* .text.lv_obj_get_style_bg_opa .text.lv_obj_get_style_bg_opa$*
      .literal.lv_obj_get_style_border_side .literal.lv_obj_get_style_border_side$* .text.lv_obj_get_style_border_side .text.lv_obj_get_style_border_side$*
      .literal.lv_obj_get_style_border_width .literal.lv_obj_get_style_border_width$* .text.lv_obj_get_style_border_width .text.lv_obj_get_style_border_width$*
      .literal.lv_obj_get_style_pad_left .literal.lv_obj_get_style_pad_left$* .text.lv_obj_get_style_pad_left .text.lv_obj_get_style_pad_left$*
      .literal.lv_obj_get_style_pad_right .literal.lv_obj_get_style_pad_right$* .text.lv_obj_get_style_pad_right .text.lv_obj_get_style_pad_right$*
      .literal.lv_obj_get_style_pad_top .literal.lv_obj_get_style_pad_top$* .text.lv_obj_get_style_pad_top .text.lv_obj_get_style_pad_top$*
      .literal.lv_obj_get_style_radius .literal.lv_obj_get_style_radius$* .text.lv_obj_get_style_radius .text.lv_obj_get_style_radius$*
      .literal.lv_obj_get_style_transform_scale_x .literal.lv_obj_get_style_transform_scale_x$* .text.lv_obj_get_style_transform_scale_x .text.lv_obj_get_style_transform_scale_x$*)
    *lv_obj_tree.c.o(
      .literal.lv_obj_get_child_count .literal.lv_obj_get_child_count$* .text.lv_obj_get_child_count .text.lv_obj_get_child_count$*
      .literal.lv_obj_get_parent .literal.lv_obj_get_parent$* .text.lv_obj_get_parent .text.lv_obj_get_parent$*)
    *lv_palette.c.o(
      .literal.lv_palette_main .literal.lv_palette_main$* .text.lv_palette_main .text.lv_palette_main$*)
    *lv_refr.c.o(
      .literal.lv_obj_redraw .literal.lv_obj_redraw$* .text.lv_obj_redraw .text.lv_obj_redraw$*
      .literal.lv_obj_refr .literal.lv_obj_refr$* .text.lv_obj_refr .text.lv_obj_refr$*
      .literal.lv_refr_get_disp_refreshing .literal.lv_refr_get_disp_refreshing$* .text.lv_refr_get_disp_refreshing .text.lv_refr_get_disp_refreshing$*)
    *lv_style.c.o(
      .literal.lv_style_prop_get_default .literal.lv_style_prop_get_default$* .text.lv_style_prop_get_default .text.lv_style_prop_get_default$*)
    *lv_text.c.o(
      .literal.lv_text_encoded_letter_next_2 .literal.lv_text_encoded_letter_next_2$* .text.lv_text_encoded_letter_next_2 .text.lv_text_encoded_letter_next_2$*
      .literal.lv_text_get_line_width .literal.lv_text_get_line_width$* .text.lv_text_get_line_width .text.lv_text_get_line_width$*
      .literal.lv_text_get_next_line .literal.lv_text_get_next_line$* .text.lv_text_get_next_line .text.lv_text_get_next_line$*
      .literal.lv_text_get_width .literal.lv_text_get_width$* .text.lv_text_get_width .text.lv_text_get_width$*
      .literal.lv_text_is_a_word .literal.lv_text_is_a_word$* .text.lv_text_is_a_word .text.lv_text_is_a_word$*
      .literal.lv_text_utf8_next .literal.lv_text_utf8_next$* .text.lv_text_utf8_next .text.lv_text_utf8_next$*)
    *lv_timer.c.o(
      .literal.lv_timer_handler_resume .literal.lv_timer_handler_resume$* .text.lv_timer_handler_resume .text.lv_timer_handler_resume$*
      .literal.lv_timer_resume .literal.lv_timer_resume$* .text.lv_timer_resume .text.lv_timer_resume$*)
    *lv_tlsf.c.o(
      .literal.adjust_request_size .literal.adjust_request_size$* .text.adjust_request_size .text.adjust_request_size$*
      .literal.block_insert .literal.block_insert$* .text.block_insert .text.block_insert$*
      .literal.block_locate_free .literal.block_locate_free$* .text.block_locate_free .text.block_locate_free$*
      .literal.block_merge_next .literal.block_merge_next$* .text.block_merge_next .text.block_merge_next$*
      .literal.block_next .literal.block_next$* .text.block_next .text.block_next$*
      .literal.block_prepare_used .literal.block_prepare_used$* .text.block_prepare_used .text.block_prepare_used$*
      .literal.block_remove .literal.block_remove$* .text.block_remove .text.block_remove$*
      .literal.block_split .literal.block_split$* .text.block_split .text.block_split$*
      .literal.lv_tlsf_block_size .literal.lv_tlsf_block_size$* .text.lv_tlsf_block_size .text.lv_tlsf_block_size$*
      .literal.lv_tlsf_free .literal.lv_tlsf_free$* .text.lv_tlsf_free .text.lv_tlsf_free$*
      .literal.lv_tlsf_malloc .literal.lv_tlsf_malloc$* .text.lv_tlsf_malloc .text.lv_tlsf_malloc$*
      .literal.mapping_insert .literal.mapping_insert$* .text.mapping_insert .text.mapping_insert$*
      .literal.remove_free_block .literal.remove_free_block$* .text.remove_free_block .text.remove_free_block$*)
    . = ALIGN(4);
    _hometiles_lvgl_iram_end = ABSOLUTE(.);
  } > iram0_0_seg
}
INSERT AFTER .iram0.text;
