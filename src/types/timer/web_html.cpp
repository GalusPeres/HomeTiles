#include "src/types/timer/web_html.h"
#include "src/core/config/config_manager.h"
#include "src/core/i18n/i18n.h"
#include "src/web/server/web_admin_utils.h"

namespace {

// One part of the length: its unit above its field.
void append_length_field(String& html, const String& tab_id, const char* field, const char* unit) {
  html += R"html(<div class="timer-length-field"><label for=")html";
  html += tab_id;
  html += "_";
  html += field;
  html += "\">";
  appendHtmlEscaped(html, unit);
  html += R"html(</label><input type="text" id=")html";
  html += tab_id;
  html += "_";
  html += field;
  html += R"html(" inputmode="numeric" maxlength="2" autocomplete="off" spellcheck="false"></div>)html";
}

}  // namespace

// One group "Timer" with the preset's length (user 2026-12-10, mockup
// build/design-mockups/timer/webadmin-timer.html): hours, minutes and
// seconds like the panel's Timer tab, each with its unit above it, so it is
// clear which number is which without a note. All empty is a link tile.
void append_timer_fields_html(String& html, const String& tab_id) {
  const auto& tr = i18n::strings(configManager.getConfig().language);
  html += R"html(
            <!-- Timer Fields -->
            <div id=")html";
  html += tab_id;
  html += R"html(_timer_tile_fields" class="type-fields">
              <div class="tile-settings-group">)html";
  appendHtmlEscaped(html, tr.timer_default_name);
  html += R"html(</div>
              <label class="timer-length-label" for=")html";
  html += tab_id;
  html += R"html(_timer_hours">)html";
  appendHtmlEscaped(html, tr.timer_length);
  html += R"html(</label>
              <div class="timer-length-fields">)html";
  append_length_field(html, tab_id, "timer_hours", tr.timer_field_hours);
  html += "<b>:</b>";
  append_length_field(html, tab_id, "timer_minutes", tr.timer_field_minutes);
  html += "<b>:</b>";
  append_length_field(html, tab_id, "timer_seconds", tr.timer_field_seconds);
  html += R"html(</div>
            </div>
)html";
}
