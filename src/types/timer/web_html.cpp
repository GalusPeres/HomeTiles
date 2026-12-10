#include "src/types/timer/web_html.h"
#include "src/core/config/config_manager.h"
#include "src/core/i18n/i18n.h"
#include "src/web/server/web_admin_utils.h"

// One group "Timer" with the preset's length (user 2026-12-10, mockup
// build/design-mockups/timer/webadmin-timer.html): empty is a link tile,
// a length ("7:00", "1:30:00", minutes alone) a preset tile. No note.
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
              <label for=")html";
  html += tab_id;
  html += R"html(_timer_length">)html";
  appendHtmlEscaped(html, tr.timer_length);
  html += R"html(</label>
              <input type="text" id=")html";
  html += tab_id;
  html += R"html(_timer_length" class="timer-length-input" inputmode="numeric" maxlength="8" autocomplete="off" spellcheck="false">
            </div>
)html";
}
