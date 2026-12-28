#include "src/types/power_flow/web_html.h"

#include "src/core/config/config_manager.h"
#include "src/core/i18n/i18n.h"
#include "src/web/server/web_admin_utils.h"

namespace {

void append_checkbox(String& html, const String& tab_id, const char* field, const char* label, bool checked) {
  html += R"html(                <label class="inline-checkbox"><input type="checkbox" id=")html";
  html += tab_id;
  html += "_";
  html += field;
  html += checked ? "\" checked> " : "\"> ";
  appendHtmlEscaped(html, label);
  html += "</label>\n";
}

// A group the editor shows elsewhere (data-tile-place; type-selection.js
// placeTileTypeParts): under Title and Icon, at the top of the settings or
// in the Color group.
void open_place(String& html, const char* place) {
  html += R"html(              <div class="tile-place" data-tile-place=")html";
  html += place;
  html += "\">\n";
}

void close_place(String& html) { html += "              </div>\n"; }

}  // namespace

// The node sensors in Home Assistant's order (solar, grid, battery, its
// charge, home) at the top of the settings, each sign option right under its
// sensor; "Show title and icon" under Title and Icon, the card in Color (user
// 2026-10-26). Every field is an entity picker of the sensor list; an empty
// node is left out of the flow. Grid and battery take one signed sensor or,
// with "Two sensors", one per direction (#150, #186): the second picker shows
// then and the first one's label names its direction (admin.js
// powerFlowSyncTwo). Without an entity of its own the tile's Auto title is
// the type's name and its icon the header's lightning bolt.
void append_power_flow_fields_html(String& html, const String& tab_id) {
  using i18n::PowerFlowLabel;
  const char* language = configManager.getConfig().language;
  html += R"html(
            <!-- Power Flow Fields -->
            <div id=")html";
  html += tab_id;
  html += R"html(_power_flow_fields" class="type-fields" data-auto-title=")html";
  appendHtmlEscaped(html, i18n::power_flow_label(language, PowerFlowLabel::Type));
  html += R"html(" data-auto-icon="lightning-bolt">
)html";
  open_place(html, "head");
  append_checkbox(html, tab_id, "flow_header", i18n::power_flow_label(language, PowerFlowLabel::ShowHeader), false);
  close_place(html);
  // `two`: the prefix of a node that takes two sensors, its first picker's
  // label then, its second picker and that one's label.
  const struct {
    const char* field;
    PowerFlowLabel label;
    const char* two;
    PowerFlowLabel two_label;
    const char* second;
    PowerFlowLabel second_label;
  } nodes[] = {{"flow_pv_entity", PowerFlowLabel::SolarPower},
               {"flow_grid_entity", PowerFlowLabel::GridPower, "flow_grid", PowerFlowLabel::GridImport,
                "flow_grid_export_entity", PowerFlowLabel::GridExport},
               {"flow_battery_entity", PowerFlowLabel::BatteryPower, "flow_battery", PowerFlowLabel::DischargePower,
                "flow_battery_charging_entity", PowerFlowLabel::ChargePower},
               {"flow_battery_charge_entity", PowerFlowLabel::BatteryCharge},
               {"flow_home_entity", PowerFlowLabel::HomePower}};
  open_place(html, "top");
  for (const auto& node : nodes) {
    html += "                ";
    appendEntityPickerField(html, tab_id, node.field, i18n::power_flow_label(language, node.label), "sensors");
    html += "\n";
    if (!node.two) continue;
    const String two = node.two;
    html += "                <div class=\"flow-sensor-options\" data-flow-one=\"";
    appendHtmlEscaped(html, i18n::power_flow_label(language, node.label));
    html += "\" data-flow-two=\"";
    appendHtmlEscaped(html, i18n::power_flow_label(language, node.two_label));
    html += "\">\n";
    append_checkbox(html, tab_id, (two + "_two").c_str(), i18n::power_flow_label(language, PowerFlowLabel::TwoSensors), false);
    append_checkbox(html, tab_id, (two + "_invert").c_str(), i18n::power_flow_label(language, PowerFlowLabel::InvertSign), false);
    html += "                </div>\n                <div id=\"";
    html += tab_id;
    html += "_" + two + "_second\" class=\"flow-second-sensor hidden\">";
    appendEntityPickerField(html, tab_id, node.second, i18n::power_flow_label(language, node.second_label), "sensors");
    html += "</div>\n";
  }
  // The consumers behind the home: one row each, a sensor and its icon
  // (admin.js renderPowerFlowUses), the button for the next one under them.
  html += "                <label id=\"" + tab_id + "_flow_uses_label\" class=\"hidden\">";
  appendHtmlEscaped(html, i18n::power_flow_label(language, PowerFlowLabel::Consumers));
  html += "</label>\n                <div id=\"" + tab_id + "_flow_uses\" class=\"flow-uses\" data-tab=\"" + tab_id +
          "\"></div>\n                <button type=\"button\" class=\"camera-entry-add\" id=\"" + tab_id +
          "_flow_use_add\" data-flow-use-add=\"" + tab_id + "\">";
  appendHtmlEscaped(html, i18n::power_flow_label(language, PowerFlowLabel::AddConsumer));
  html += "</button>\n";
  close_place(html);
  open_place(html, "color");
  append_checkbox(html, tab_id, "flow_card", i18n::power_flow_label(language, PowerFlowLabel::ShowCard), true);
  close_place(html);
  html += R"html(            </div>
)html";
}
