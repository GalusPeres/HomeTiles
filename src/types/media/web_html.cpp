#include "src/types/media/web_html.h"

#include "src/core/config/config_manager.h"
#include "src/core/i18n/i18n.h"
#include "src/types/switch/web_html.h"
#include "src/web/server/web_admin_utils.h"

void append_media_fields_html(String& html, const String& tab_id) {
  const auto& tr = i18n::strings(configManager.getConfig().language);

  html += R"html(
            <!-- Media Fields -->
            <div id=")html";
  html += tab_id;
  html += R"html(_media_fields" class="type-fields">
              )html";
  appendEntityPickerField(html, tab_id, "media_entity", tr.media_entity, "media");
  // The popup's layout like the Climate tile's (media_popup_layout,
  // sensor_display_mode): the cover left (0) or centred (1).
  const SwitchChoice layouts[] = {{"0", tr.media_layout_cover_left}, {"1", tr.media_layout_cover_center}};
  append_switch_choice(html, tab_id, "media_layout", tr.media_popup_layout, layouts, 2);
  // The tile's extra controls (#159, tile_extras.h, kMedia*Bit in key_code):
  // a heading like the popup's choice, two checkboxes like Power flow's.
  html += R"html(              <label class="switch-choice-label">)html";
  appendHtmlEscaped(html, tr.media_tile_extras);
  html += "</label>\n";
  const struct {
    const char* field;
    const char* label;
  } options[] = {{"media_volume", tr.media_tile_volume}, {"media_more", tr.media_tile_more}};
  for (const auto& option : options) {
    html += R"html(              <label class="inline-checkbox"><input type="checkbox" id=")html";
    html += tab_id;
    html += "_";
    html += option.field;
    html += "\"> ";
    appendHtmlEscaped(html, option.label);
    html += "</label>\n";
  }
  html += R"html(
            </div>
)html";
}
