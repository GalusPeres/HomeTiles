import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import os from 'node:os';
import {spawnSync} from 'node:child_process';
import {fileURLToPath} from 'node:url';
import {cppFunctionDefinitions} from '../../lib/cpp-source.mjs';
import {lvglHost} from '../../lib/lvgl-host.mjs';
import deviceCatalog from '../../device-catalog.js';
import {valueUnitSource} from '../../lib/value-unit-source.mjs';
import {ruleIconSource} from '../../lib/rule-icon-source.mjs';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = file => fs.readFileSync(path.join(root, file), 'utf8').replace(/\r\n/g, '\n');
const popup = read('src/ui/popups/sensor/sensor_popup.cpp');
const control = read('src/types/value/value_control.cpp');
const fn = (source, name) => {
  const result = cppFunctionDefinitions(source).find(f => f.name === name);
  assert(result, name);
  return result.source;
};
const host = await lvglHost(root);
const jsonInclude = [process.env.ARDUINOJSON_INCLUDE, path.join(os.homedir(), 'Documents/Arduino/libraries/ArduinoJson/src')]
  .filter(Boolean).find(p => fs.existsSync(path.join(p, 'ArduinoJson.h')));
if (!host || !jsonInclude) {
  console.log('SKIP: History lifecycle rendering needs LVGL, ArduinoJson and a host compiler');
  process.exit(0);
}
const out = path.join(root, 'build/tests/editable-history-lvgl');
fs.mkdirSync(out, {recursive: true});
fs.writeFileSync(path.join(out,'esp_heap_caps.h'),'#pragma once\n#include <cstdlib>\n#define MALLOC_CAP_SPIRAM 1\n#define MALLOC_CAP_8BIT 2\n#define MALLOC_CAP_INTERNAL 4\ninline void* heap_caps_malloc(size_t n,int){return malloc(n);}\ninline void* heap_caps_aligned_alloc(size_t,size_t n,int){return malloc(n);}\ninline void heap_caps_free(void*p){free(p);}\n');
const layout = read('src/ui/popups/popup_layout.h');
const geometry = layout.slice(layout.indexOf('namespace popup_layout {'), layout.indexOf('// Standard popup close button.')) + '}';
const chartBuild = popup.slice(popup.indexOf('  // Chart wrapper: Y-axis labels'), popup.indexOf('  lv_obj_move_foreground(ctx->icon_label);'));
const rangeBuild = popup.slice(popup.indexOf('  lv_obj_t* range_row = lv_obj_create(card);'), popup.indexOf('  set_range_buttons_visible(ctx, false);', popup.indexOf('  lv_obj_t* range_row = lv_obj_create(card);')));
const readoutFunctions = ['get_value_font', 'set_label_text_if_changed', 'numeric_fraction_digits', 'popup_digits', 'apply_decimals',
  'sensor_value_display', 'readout_target', 'readout_cursor_area', 'invalidate_readout_cursor', 'drawn_in_one_piece', 'on_readout_cursor_draw', 'show_readout_band',
  'settle_readout_dot', 'clear_sensor_readout', 'move_readout_cursor', 'place_readout_dot', 'append_readout_time', 'binary_state_identifier_text', 'write_state_history_label',
  'apply_chart_readout', 'apply_timeline_readout', 'apply_sensor_readout', 'on_sensor_readout_apply', 'sensor_readout_graph',
  'sensor_readout_is_latest', 'release_readout_dot', 'on_sensor_readout_end', 'refresh_sensor_readout',
  'build_readout_band', 'keep_chart_history', 'attach_chart_readout', 'attach_timeline_readout',
  // The graph's picture: area, grid lines and line (mockups sensor-graph-2 and -3).
  'graph_picture', 'on_chart_area_draw'];
const cpp = `
#include <lvgl.h>
#include "src/ui/popups/popup_first_frame.h"
#include "src/ui/popups/popup_open.h"
#include "src/ui/popups/popup_graph_readout.h"
#include "src/ui/shared/drag_frames.h"
void drag_frames::attach(lv_obj_t*){}  // test-drag-frames-lvgl.mjs
#include "src/ui/popups/readout_dot.h"
#include "src/ui/shared/area_graph.h"
#include <lvgl_private.h>
// The graph's drawing (defined with the readout functions below).
static void on_chart_area_draw(lv_event_t*);
void hide_popup_shell(lv_obj_t*){}
lv_obj_t* header_value_source=nullptr;
void show_popup_shell(lv_obj_t*,lv_obj_t*,lv_obj_t*,lv_obj_t*,lv_obj_t*,void(*)()=nullptr,lv_obj_t* value=nullptr){header_value_source=value;}
#include "src/ui/shared/title_label.h"
#include "src/ui/popups/popup_nav_style.h"
void popup_shell_control_fill(uint32_t,uint32_t,lv_color_t&c,lv_opa_t&o,bool*t){c=lv_color_white();o=40;if(t)*t=false;}
void popup_shell_control_raised_fill(uint32_t,uint32_t,lv_color_t&c,lv_opa_t&o){c=lv_color_white();o=80;}
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>
#include <fstream>
#include <iostream>
#include <ArduinoJson.h>
extern "C" { LV_FONT_DECLARE(ui_font_12); LV_FONT_DECLARE(ui_font_14); LV_FONT_DECLARE(ui_font_16); LV_FONT_DECLARE(ui_font_20); LV_FONT_DECLARE(ui_font_24);
LV_FONT_DECLARE(ui_font_28); LV_FONT_DECLARE(ui_font_32); LV_FONT_DECLARE(ui_font_40); LV_FONT_DECLARE(ui_font_48);
LV_FONT_DECLARE(ui_font_56); LV_FONT_DECLARE(ui_font_64); LV_FONT_DECLARE(ui_font_72); LV_FONT_DECLARE(ui_font_80); LV_FONT_DECLARE(ui_font_96); }
${valueUnitSource(root)}
class String : public std::string {public:
 using std::string::string; using std::string::operator=; String()=default; String(const std::string& value):std::string(value){}
 bool isEmpty()const{return empty();} bool equalsIgnoreCase(const char* other)const{String a=*this,b=other;a.toLowerCase();b.toLowerCase();return a==b;}
 bool equalsIgnoreCase(const String& other)const{return equalsIgnoreCase(other.c_str());}
 void trim(){auto a=find_first_not_of(" ");if(a==npos){clear();return;}*this=substr(a,find_last_not_of(" ")-a+1);}
 void toLowerCase(){std::transform(begin(),end(),begin(),[](unsigned char c){return std::tolower(c);});}
 char charAt(size_t i)const{return at(i);}
 using std::string::replace;
 void replace(const char* from,const char* to){const std::string a=from,b=to;for(size_t p=find(a);p!=npos;p=find(a,p+b.size()))std::string::replace(p,a.size(),b);}
};
struct Config{const char* language="en";};struct Manager{Config cfg;const Config& getConfig(){return cfg;}}configManager;
namespace i18n {
 const char* binary_sensor_label(const char*,int n){static const char* labels[]={"","","History","Activity","History unavailable","No activity","24H","7D"};return labels[n];}
 const char* binary_sensor_state_label(const char*,const String& state,const String&){return state=="on"?"On":state=="off"?"Off":state=="unknown"?"Unknown":"Unavailable";}
 struct Strings{const char* loading="Loading";};const Strings& strings(const char*){static Strings s;return s;}
 String format_number(const char*,float value,int decimals){char text[64];snprintf(text,sizeof(text),"%.*f",decimals,value);return text;}
 String localize_numeric_text(const char*,const String& value){return value;}
 String format_decimals(const char*,const String& value,uint8_t decimals){if(decimals==0xFF)return value;char* end=nullptr;const float number=strtof(value.c_str(),&end);if(end==value.c_str()||*end)return value;return format_number(nullptr,number,decimals>6?6:decimals);}
}
// Formatting and transport are outside this test. Layout, LVGL objects,
// history parsing, visibility, timeline drawing and row reuse are real code.
String normalize_state_live_value(const String& value){return value;}
String normalize_state_history_value(const String& value){return value;}
String format_state_history_label(const String& value){return value;}
String format_state_history_date(uint64_t){return "Today · 09/07/2026";}
String format_binary_activity_time(uint64_t,bool){return "11:16:39 AM";}
uint32_t ticks=100;uint32_t millis(){return ticks;}uint32_t micros(){return ticks*1000;}
struct Logger{void println(const char*){}template<class... T>void printf(const char*,T...){}}Serial;
int opening_layout_calls=0;
void counted_opening_layout(lv_obj_t* object){++opening_layout_calls;lv_obj_update_layout(object);}
#define lv_obj_update_layout counted_opening_layout
namespace Device { constexpr int kGridGap = SCREEN_WIDTH == 480 ? 10 : 16; }  // the profile's grid gap (popup header rule)
${geometry}
#undef lv_obj_update_layout
${popup.slice(popup.indexOf('constexpr int kBinaryTimelineHeight') - '#if defined(DEVICE_LAYOUT_480X480)\n'.length, popup.indexOf('struct HistoryRangeConfig'))}
constexpr int kCardWidth=popup_layout::kCardWidth,kCardPad=popup_layout::kCardPad,kTimeLabelGap=popup_layout::scale480(12),kTimeLabelExtra=kTimeLabelGap-popup_layout::scale480(8),kChartHeight=popup_layout::contentScale(325)-kTimeLabelExtra,kTimeAxisMarkerCount=8,kChartLineWidth=popup_layout::scale(4),kHistoryPoints24h=288;
${popup.slice(popup.indexOf('// The numeric graph (mockup'), popup.indexOf('constexpr uint16_t kHistoryHours24h'))}
constexpr int kRangeButtonWidth=popup_layout::scale(92),kRangeButtonHeight=popup_layout::kNavHeight,kRangeButtonGap=popup_layout::scale(10);
#if defined(DEVICE_LAYOUT_480X480)
constexpr int kTimeAxisHeight=20;
#elif defined(DEVICE_LAYOUT_1024X600)
constexpr int kTimeAxisHeight=24;
#else
constexpr int kTimeAxisHeight=20;
#endif
constexpr size_t kBinaryMaxActivityEntries=96,kBinaryMaxSegments=96,kBinaryMaxTimelineBins=768,kStateHistoryMaxPaletteEntries=16;
#include "src/core/memory/psram_allocator.h"
struct EditableControl;
${popup.match(/struct HistoryRangeConfig \{[\s\S]*?\n};/)[0]}
${popup.match(/struct SensorPopupContext \{[\s\S]*?\n};/)[0]}
${read('src/ui/popups/sensor/sensor_popup.h').match(/struct SensorPopupInit \{[\s\S]*?\n};/)[0]}
SensorPopupContext* g_sensor_popup_ctx=nullptr;PopupFirstFrame g_sensor_first_frame;SensorPopupInit g_pending_sensor_init;bool g_sensor_open_pending=false;bool g_sensor_early_history=false;
struct Pending{bool valid=false;String entity_id;std::string payload;}g_pending_history,g_pending_binary_state;
// clear_chart() and clear_binary_history() drop a kept readout.
static void clear_sensor_readout(SensorPopupContext*);static void refresh_sensor_readout(SensorPopupContext*);
static void move_readout_cursor(SensorPopupContext*,uint8_t,int32_t,int32_t,int32_t,int32_t);
struct EditableValue{String kind,state="32",unit="%";bool available=true,valid=true,has_state=true;};
struct Bridge{String payload="number";String findEditableValue(const String&){return payload;}String findSensorInitialValue(const String&){return "";}}haBridgeConfig;
EditableValue parse_editable_value(const String&p){EditableValue v;v.kind=String(p.substr(0,p.find('|')));return v;}
uint32_t editable_value_generation(){return 1;}
String editable_display_value(const EditableValue& value){return value.state+" "+value.unit;}
String editable_display_number(const EditableValue& value){return value.state;}
String editable_display_unit(const EditableValue& value){return value.unit;}
// Locale lookups of the readout; formatting, snapping and drawing are real.
bool readout_12h=false;
bool readout_twelve_hour(){return readout_12h;}
char readout_decimal_separator(){return '.';}
const char* get_weekday_abbrev(uint8_t day){static const char* names[]={"Sun","Mon","Tue","Wed","Thu","Fri","Sat"};return names[day%7];}
String short_date_label(const struct tm&){return String("1. Jan");}
void editable_control_close(EditableControl*){}void editable_control_open(EditableControl*,const String&){}void editable_control_follow_colors(EditableControl*){}
bool isMdiIconDisabled(const String&){return false;}String getMdiChar(const String&){return "";}

void update_binary_state(SensorPopupContext*,const String&,bool,const String&,uint64_t,const String&){assert(false);}
void hide_pin_popup(){}void hide_camera_popup(){}void hide_climate_popup(){}void hide_cover_popup(){}void hide_light_popup(){}void hide_weather_popup(){}void hide_energy_popup(){}void hide_media_popup(){}void hide_device_popup(){}void hide_calendar_popup(){}void hide_vacuum_popup(){}
void viewNavigationPopupShown(lv_obj_t*,const char*){}
HistoryRangeConfig get_history_range_config(SensorHistoryRange r){return r==SensorHistoryRange::Day7?HistoryRangeConfig{168,35,288}:r==SensorHistoryRange::Hours6?HistoryRangeConfig{6,1,360}:HistoryRangeConfig{24,5,288};}
${fn(control, 'editable_control_height')}
${['set_label_style','set_range_buttons_visible','show_hours_button','style_range_button','update_range_buttons','accept_editable_history_range','clear_chart'].map(n => fn(popup,n)).join('\n')}
void build_chart(SensorPopupContext* ctx){auto* body_box=ctx->body_box;${chartBuild}}
${fn(popup,'measure_label_text_width')}
int calc_time_axis(const SensorPopupContext* ctx,String* labels,float* fracs,int){int count=ctx->history_range==SensorHistoryRange::Day7?7:4;for(int i=0;i<count;++i){labels[i]=std::to_string(i);fracs[i]=float(i)/(count-1);}return count;}
int calc_day7_boundary_axis(float*,int){return 0;}
static void refresh_binary_activity_rows(SensorPopupContext*,bool force=false);
bool is_popup_visible(SensorPopupContext*);
static void attach_timeline_readout(SensorPopupContext*);
static void keep_chart_history(SensorPopupContext*,const std::vector<float>&,int32_t,uint64_t,uint64_t,uint16_t);
int history_layout_calls=0;
// The zero line's label (defined with the readout functions below).
static uint8_t popup_digits(const SensorPopupContext*,float);
${['chart_extremes','graph_zero_row','zero_label_text','place_zero_label','update_binary_time_axis','update_y_axis_layout','resize_editable_chart','editable_control_top','layout_editable_history','extract_epoch','list_items','extract_numeric','binary_state_code','binary_state_color','binary_state_priority','binary_state_identifier','state_history_color','local_date_key','on_binary_timeline_draw','refresh_binary_labels','refresh_binary_activity_rows','on_binary_activity_scroll','clear_binary_history','ensure_binary_view','binary_timeline_hex_nibble','decode_state_timeline'].map(n => n==='layout_editable_history' ? fn(popup,n).replace('{','{ ++history_layout_calls;') : fn(popup,n)).join('\n')}
${readoutFunctions.map(n => fn(popup,n)).join('\n')}
void update_value_label(SensorPopupContext*ctx,const String& value,const String& unit){ctx->unit=unit;if(ctx->value_label)lv_label_set_text(ctx->value_label,value.c_str());}
void apply_binary_history_payload(SensorPopupContext*,DynamicJsonDocument&){assert(false&&"Unexpected binary response");}
${fn(popup,'apply_state_history_payload')}
${fn(popup,'apply_history_payload')}
${fn(popup,'editable_history_fingerprint')}
int requests=0;
void request_history_for_context(SensorPopupContext*ctx){ctx->editable_history_id=std::to_string(++requests);ctx->history_request_fingerprint=editable_history_fingerprint(ctx->entity_id);}
// Editable values never ask early (request_history_early's first check,
// test-sensor-popup-early-history.mjs); they keep the request after the first frame.
void request_history_early(const SensorPopupInit&){g_sensor_early_history=false;}
#include "src/tiles/config/tile_icon_colors.h"
${ruleIconSource(root, {codepoint: true})}
${['popup_icon_state_known','apply_popup_icon_color','apply_editable_icon_color','show_header_value'].map(n=>fn(popup,n)).join('\n')}
${fn(popup,'apply_sensor_header')}
${fn(popup,'apply_sensor_header_value')}
${fn(popup,'apply_init_to_context')}
void build_popup_shell(SensorPopupContext*,const SensorPopupInit&){assert(false&&"Reopening must reuse the existing shell");}
void build_popup_body(SensorPopupContext*){}
bool is_popup_visible(SensorPopupContext*c){return c&&c->card&&!lv_obj_has_flag(c->card,LV_OBJ_FLAG_HIDDEN);}
${fn(popup,'reusable_sensor_body')}
${fn(popup,'finish_sensor_popup_open')}
${['set_sensor_popup_visible','show_sensor_popup','hide_sensor_popup'].map(n=>fn(popup,n)).join('\n')}
${fn(popup,'on_range_click')}
void build_range_buttons(SensorPopupContext*ctx){auto*card=ctx->card;${rangeBuild}}
lv_obj_t* box(lv_obj_t*parent){auto*obj=lv_obj_create(parent);lv_obj_remove_style_all(obj);lv_obj_set_width(obj,LV_PCT(100));lv_obj_remove_flag(obj,LV_OBJ_FLAG_SCROLLABLE);return obj;}
bool shown(lv_obj_t*obj){return !lv_obj_has_flag(obj,LV_OBJ_FLAG_HIDDEN);}
// A real pointer device drives the graph readout through LVGL input processing.
lv_point_t touch_point{};bool touch_down=false;lv_indev_t* touch=nullptr;
void touch_at(int x,int y){touch_point={x,y};touch_down=true;lv_indev_read(touch);}
void touch_release(){touch_down=false;lv_indev_read(touch);}
bool white_at(const std::vector<uint32_t>&pixels,int x,int y){return (pixels[y*SCREEN_WIDTH+x]&0xffffff)==0xffffff;}
bool near_color(uint32_t pixel,uint32_t color){for(int shift:{0,8,16}){const int a=(pixel>>shift)&255,b=(color>>shift)&255;if(std::abs(a-b)>12)return false;}return true;}
void snapshot(const char*file,const std::vector<uint32_t>&pixels){std::ofstream out(file,std::ios::binary);auto u16=[&](uint16_t v){out.write(reinterpret_cast<char*>(&v),2);};auto u32=[&](uint32_t v){out.write(reinterpret_cast<char*>(&v),4);};out.write("BM",2);u32(54+pixels.size()*4);u32(0);u32(54);u32(40);u32(SCREEN_WIDTH);u32(-SCREEN_HEIGHT);u16(1);u16(32);u32(0);u32(pixels.size()*4);u32(0);u32(0);u32(0);u32(0);out.write(reinterpret_cast<const char*>(pixels.data()),pixels.size()*4);}
// The history's values (a Number graph); a run below zero gets a zero line.
std::vector<int> history_values{20,60,100,40,80};
int main(int argc,char**argv){
 lv_init();auto*display=lv_display_create(SCREEN_WIDTH,SCREEN_HEIGHT);std::vector<uint32_t>pixels(SCREEN_WIDTH*SCREEN_HEIGHT);
 lv_display_set_color_format(display,LV_COLOR_FORMAT_XRGB8888);lv_display_set_buffers(display,pixels.data(),nullptr,pixels.size()*4,LV_DISPLAY_RENDER_MODE_FULL);
 lv_display_set_flush_cb(display,[](lv_display_t*d,const lv_area_t*,uint8_t*){lv_display_flush_ready(d);});
 lv_theme_default_init(display,lv_color_hex(0x26A69A),lv_color_hex(0xC14444),false,&ui_font_20);
 auto*card=box(lv_screen_active());lv_obj_set_size(card,popup_layout::kCardWidth,popup_layout::kCardHeight);lv_obj_center(card);lv_obj_set_style_pad_all(card,popup_layout::kCardPad,0);lv_obj_set_style_bg_color(card,lv_color_hex(0x2A2A2A),0);lv_obj_set_style_bg_opa(card,LV_OPA_COVER,0);
 SensorPopupContext ctx;ctx.card=card;ctx.body_box=box(card);build_chart(&ctx);ctx.editable=true;ctx.state_history_mode=true;ctx.entity_id="test.entity";
 build_range_buttons(&ctx);
 ensure_binary_view(&ctx);
 auto geometry=[&](){lv_obj_update_layout(card);return std::vector<int>{lv_obj_get_y(ctx.body_box),lv_obj_get_height(ctx.body_box),lv_obj_get_y(ctx.binary_activity_title),lv_obj_get_y(ctx.binary_activity_viewport),lv_obj_get_height(ctx.binary_activity_viewport),lv_obj_get_height(ctx.chart_wrap)};};
 auto axes=[&](bool categorical){for(int i=0;i<kTimeAxisMarkerCount;++i){bool expected=categorical&&i<(ctx.history_range==SensorHistoryRange::Day7?7:4);assert(shown(ctx.binary_time_labels[i])==expected&&"Categorical axes must never enter Number or Time Activity");}};
 auto payload=[&](bool empty=false,bool error=false){auto cfg=get_history_range_config(ctx.editable_requested_range);JsonDocument doc;doc["entity_id"]="test.entity";doc["request_id"]=ctx.editable_history_id.c_str();doc["hours"]=cfg.hours;doc["period_minutes"]=cfg.period_minutes;doc["kind"]="editable";doc["unit"]="%";doc["range_start"]=1788768000;doc["range_end"]=1788854400;doc["history_available"]=!error;
  if(error)doc["error"]="recorder_unavailable";
  auto values=doc["values"].to<JsonArray>();auto activity=doc["activity"].to<JsonArray>();auto palette=doc["palette"].to<JsonArray>();palette.add("Home");palette.add("Office");
  if(!empty&&!error){for(int v:history_values)values.add(v);for(int i=0;i<40;++i){auto item=activity.add<JsonObject>();item["timestamp"]=1788854400+i*60;item["state"]=ctx.editable_kind=="time"?"17:00:00":ctx.editable_kind=="select"?"Home":"32";}doc["timeline_points"]=4;doc["timeline_encoding"]="palette4-hex";doc["timeline_data"]="0011";}
  String result;serializeJson(doc,static_cast<std::string&>(result));return result;
 };
 int section_top=-1,select_activity_y=-1,select_viewport_height=-1;
 for(int cycle=0;cycle<3;++cycle)for(const char*kind:{"select","time","number","date","number","datetime","select"}){
  ctx.editable_kind=kind;ctx.history_range=ctx.editable_requested_range=SensorHistoryRange::Day24;layout_editable_history(&ctx);
  auto expected=geometry();if(section_top<0)section_top=expected[0];if(ctx.editable_kind=="number"||ctx.editable_kind=="select")assert(expected[0]==section_top&&"Number and Select must share the first section baseline");if(ctx.editable_kind=="time")assert(expected[0]>section_top&&expected[0]-section_top<=popup_layout::scale(28));
  assert(expected[3]+expected[4]==expected[1]&&"Every Activity viewport must fill the available body down to the footer gap");
  // This is the production reuse/open sequence, including the clear that
  // previously exposed an old categorical axis after layout had hidden it.
  clear_binary_history(&ctx);clear_chart(&ctx,288);request_history_for_context(&ctx);axes(ctx.editable_kind=="select");
  const bool numeric=ctx.editable_kind=="number",temporal=ctx.editable_kind!="select"&&!numeric;
  if(ctx.editable_kind=="select"){
   select_activity_y=expected[2];select_viewport_height=expected[4];
   lv_area_t heading,bar;lv_obj_get_coords(ctx.binary_history_title,&heading);lv_obj_get_coords(ctx.binary_timeline,&bar);
   assert(bar.y1>heading.y2&&bar.y1-heading.y2<=popup_layout::scale(20)&&"The categorical bar must directly follow History without a numeric graph allocation");
  }
  if(numeric){assert(expected[2]>select_activity_y&&expected[4]<=select_viewport_height&&"Compact Select history must leave more room for Activity than a numeric graph");}
  assert(geometry()==expected);assert(shown(ctx.chart_wrap)==numeric);assert(shown(ctx.binary_timeline)==(!numeric&&!temporal));assert(shown(ctx.binary_history_title)==!temporal);
  for(auto range:{SensorHistoryRange::Day24,SensorHistoryRange::Day7,SensorHistoryRange::Day24}){
   lv_obj_send_event(range==SensorHistoryRange::Day7?ctx.range_week_btn:ctx.range_day_btn,LV_EVENT_CLICKED,nullptr);
   assert(geometry()==expected);axes(ctx.editable_kind=="select");
   const String valid=payload();apply_history_payload(&ctx,valid.c_str());
   assert(geometry()==expected&&"History replies must preserve section allocations");axes(ctx.editable_kind=="select");
   assert(shown(ctx.chart_wrap)==numeric&&"Activity parsing must not hide a Number graph");
   assert(ctx.binary_activity.size()==40&&shown(ctx.binary_activity_rows[0]));
   assert(!shown(ctx.binary_history_status));
   lv_obj_update_layout(card);lv_area_t body,activity;lv_obj_get_coords(ctx.body_box,&body);lv_obj_get_coords(ctx.binary_activity_viewport,&activity);
   if(ctx.editable_kind=="select"){
    lv_area_t bar,axis,heading;lv_obj_get_coords(ctx.binary_timeline,&bar);lv_obj_get_coords(ctx.binary_time_labels[0],&axis);lv_obj_get_coords(ctx.binary_activity_title,&heading);
    assert(axis.y1>bar.y2&&axis.y1-bar.y2<=popup_layout::scale(8)&&"Time labels must stay directly below the categorical bar");
    assert(heading.y1>axis.y2&&heading.y1-axis.y2<=popup_layout::scale(16)&&"Activity must follow the compact categorical axis");
    if(cycle==0)std::cout<<"Compact Select "<<SCREEN_WIDTH<<"x"<<SCREEN_HEIGHT<<": bar/axis gap="<<axis.y1-bar.y2<<", axis/Activity gap="<<heading.y1-axis.y2<<", Activity height="<<expected[4]<<"\\n";
   }
   assert(activity.y2<=body.y2&&activity.y2-activity.y1+1>=kBinaryActivityRowHeight);
   lv_area_t footer;lv_obj_get_coords(ctx.range_row,&footer);
   assert(footer.y1-activity.y2==popup_layout::scale(12)+1&&"All modes must use the same small gap above the real range buttons");
   const int max_scroll=40*kBinaryActivityRowHeight-lv_obj_get_height(ctx.binary_activity_viewport);
   const auto child_count=lv_obj_get_child_count(ctx.binary_activity_viewport);
   for(int offset:{0,kBinaryActivityRowHeight/2,max_scroll/2,max_scroll,0}){
    lv_obj_scroll_to_y(ctx.binary_activity_viewport,offset,LV_ANIM_OFF);lv_obj_update_layout(card);
    const int actual_scroll=lv_obj_get_scroll_y(ctx.binary_activity_viewport);
    const int first=actual_scroll/kBinaryActivityRowHeight;
    const int last=std::min(39,(actual_scroll+lv_obj_get_height(ctx.binary_activity_viewport)-1)/kBinaryActivityRowHeight);
    for(int index=first;index<=last;++index){
     const int slot=index%kBinaryActivityPoolRows;
     assert(shown(ctx.binary_activity_rows[slot])&&ctx.binary_activity_row_indices[slot]==static_cast<size_t>(index)&&"Every visible Activity row, including the bottom partial row, must be populated while scrolling");
    }
    assert(lv_obj_get_child_count(ctx.binary_activity_viewport)==child_count&&"Scrolling must reuse the existing row pool");
   }
   if(numeric){assert(lv_chart_get_point_count(ctx.chart)==5);assert(lv_chart_get_series_y_array(ctx.chart,ctx.series)[2]>0);lv_area_t graph;lv_obj_get_coords(ctx.chart_wrap,&graph);assert(graph.y2<activity.y1);lv_refr_now(display);lv_area_t chart;lv_obj_get_coords(ctx.chart,&chart);int bright=0;for(int y=chart.y1+2;y<chart.y2-2;++y)for(int x=chart.x1+2;x<chart.x2-2;++x)if((pixels[y*SCREEN_WIDTH+x]&0xffffff)==0xffffff)++bright;assert(bright>20&&"The numeric series must actually render");}
   if(cycle==0&&argc>1){lv_refr_now(display);snapshot((String(argv[1])+"-"+kind+"-"+std::to_string(get_history_range_config(range).hours)+".bmp").c_str(),pixels);}
   const auto count=ctx.binary_activity.size();apply_history_payload(&ctx,R"({"entity_id":"other.entity"})");assert(ctx.binary_activity.size()==count&&geometry()==expected);
  }
  apply_history_payload(&ctx,payload(true).c_str());assert(ctx.binary_activity.empty()&&shown(ctx.binary_activity_status)&&geometry()==expected);axes(ctx.editable_kind=="select");
  apply_history_payload(&ctx,payload(false,true).c_str());assert(shown(ctx.binary_history_status)&&geometry()==expected);axes(ctx.editable_kind=="select");
  apply_history_payload(&ctx,payload().c_str());assert(!shown(ctx.binary_history_status)&&geometry()==expected&&shown(ctx.chart_wrap)==numeric);
  if(numeric){
   JsonDocument invalid;deserializeJson(invalid,payload());invalid["period_minutes"]=99;invalid["values"]=nullptr;String json;serializeJson(invalid,static_cast<std::string&>(json));const auto count=ctx.binary_activity.size();const auto range=ctx.history_range;apply_history_payload(&ctx,json.c_str());assert(ctx.binary_activity.size()==count&&ctx.history_range==range);
   deserializeJson(invalid,payload(false,true));invalid.remove("values");json.clear();serializeJson(invalid,static_cast<std::string&>(json));apply_history_payload(&ctx,json.c_str());assert(!ctx.history_loaded&&shown(ctx.binary_history_status)&&ctx.binary_activity.empty());
  }
 }
 // Execute the actual open/rebind/hide path on the populated LVGL shell.
 // History data and rows must survive a warm reopen; changed metadata, state
 // during an in-flight request, locale, range and entity force fresh history.
 ctx.overlay=box(lv_screen_active());lv_obj_set_size(ctx.overlay,SCREEN_WIDTH,SCREEN_HEIGHT);lv_obj_set_parent(card,ctx.overlay);
 ctx.value_box=box(card);ctx.value_label=lv_label_create(ctx.value_box);ctx.control_row=box(card);
 // Finger readout on the real Number graph and Select timeline. The old value
 // row is the readout band; for editors it covers their band while touching.
 lv_obj_set_height(ctx.value_box,popup_layout::kValueHeight);lv_obj_set_y(ctx.value_box,popup_layout::kValueY-kContentLiftY);lv_obj_add_flag(ctx.value_box,LV_OBJ_FLAG_HIDDEN);
 lv_obj_set_height(ctx.control_row,popup_layout::kValueHeight);
 build_readout_band(&ctx);attach_chart_readout(&ctx);lv_obj_move_foreground(ctx.value_box);
 touch=lv_indev_create();lv_indev_set_type(touch,LV_INDEV_TYPE_POINTER);lv_indev_set_read_cb(touch,[](lv_indev_t*,lv_indev_data_t*data){data->point=touch_point;data->state=touch_down?LV_INDEV_STATE_PRESSED:LV_INDEV_STATE_RELEASED;});
 auto load_kind=[&](const char*kind){ctx.editable_kind=kind;ctx.history_range=ctx.editable_requested_range=SensorHistoryRange::Day24;layout_editable_history(&ctx);clear_binary_history(&ctx);clear_chart(&ctx,288);request_history_for_context(&ctx);apply_history_payload(&ctx,payload().c_str());lv_obj_update_layout(card);lv_refr_now(display);};
 {
  load_kind("number");
  const auto display_events=lv_display_get_event_count(display);const int control_y=lv_obj_get_y(ctx.control_row);
  lv_area_t content,wrap;lv_obj_get_content_coords(ctx.chart,&content);lv_obj_get_coords(ctx.chart_wrap,&wrap);const int width=lv_area_get_width(&content);
  touch_at(content.x1+width/2,content.y1+ctx.chart_height/2);
  assert(ctx.readout.active()&&!shown(ctx.readout_value_label)&&"A press is applied with the next display refresh, not in the input event");
  lv_refr_now(display);
  assert(ctx.readout_kind==kReadoutChart&&ctx.readout_point==2&&strcmp(ctx.readout_value_text,"100")==0&&strcmp(value_unit::unit_text(ctx.readout_value_label),"%")==0&&"The readout snaps to the touched history point");
  assert(strlen(ctx.readout_time_text)==5&&ctx.readout_time_text[2]==':'&&"24H readouts show the local clock time");
  assert(shown(ctx.value_box)&&shown(ctx.readout_time_label)&&shown(ctx.readout_value_label));
  assert(lv_obj_get_y(ctx.value_box)==control_y&&lv_obj_get_style_bg_opa(ctx.value_box,LV_PART_MAIN)==LV_OPA_COVER&&"The readout covers the editor band only while touching");
  lv_point_t point;lv_chart_get_point_pos_by_id(ctx.chart,ctx.series,2,&point);lv_area_t chart_area;lv_obj_get_coords(ctx.chart,&chart_area);
  const int cursor_x=wrap.x1+ctx.readout_x,dot_y=wrap.y1+ctx.readout_y;
  assert(cursor_x==chart_area.x1+point.x&&dot_y==chart_area.y1+point.y&&"The dot sits on the real history point");
  assert(white_at(pixels,cursor_x,content.y2-2)&&"A thin white line marks the touched time");
  assert(white_at(pixels,cursor_x,dot_y)&&"The dot is white");
  assert(near_color(pixels[(dot_y+kReadoutDotSize/2-kReadoutDotRing+1)*SCREEN_WIDTH+cursor_x],0x2A2A2A)&&"The dot's ring uses the card color");
  assert(!white_at(pixels,cursor_x+kReadoutLineWidth+2,content.y2-2)&&"The cursor line stays thin");
  // Between two points the line goes with the finger, pixel by pixel, and the
  // dot along the curve; it moved in stairs before (user 2026-12-23). The time
  // and value are a real point's all the while.
  {lv_point_t next;lv_chart_get_point_pos_by_id(ctx.chart,ctx.series,3,&next);
   const int from=chart_area.x1+point.x,to=chart_area.x1+next.x;assert(to-from>10);int changes=0,last_point=2,last_y=ctx.readout_y;
   for(int x=from;x<=to;++x){lv_tick_inc(18);touch_at(x,content.y1+5);lv_refr_now(display);
    assert(wrap.x1+ctx.readout_x==x&&"The cursor line stays under the finger");
    const double on_curve=point.y+(next.y-point.y)*double(x-from)/(to-from);
    assert(std::abs(chart_area.y1+on_curve-(wrap.y1+ctx.readout_curve_y))<=1.01&&"The dot follows the curve");
    assert(std::abs(ctx.readout_y-ctx.readout_curve_y)<=3&&"A finger moving slowly has the dot on the curve, at its corners too");
    assert(std::abs(ctx.readout_y-last_y)<=std::abs(next.y-point.y)/(to-from)+2);last_y=ctx.readout_y;
    assert((ctx.readout_point==2||ctx.readout_point==3)&&"The value is a real history point's");
    if(ctx.readout_point!=last_point){++changes;last_point=ctx.readout_point;assert(std::abs(x-(from+to)/2)<=1);}
    assert(white_at(pixels,x,content.y2-2));}
   assert(changes==1&&ctx.readout_point==3);
   // Over a gap it stays at the nearest real point.
   int32_t*values=lv_chart_get_series_y_array(ctx.chart,ctx.series);const int32_t kept=values[3];values[3]=LV_CHART_POINT_NONE;
   touch_at(from+(to-from)/3,content.y1+5);lv_refr_now(display);assert(ctx.readout_point==2&&wrap.x1+ctx.readout_x==from&&"No curve, no place between");
   values[3]=kept;touch_at(from,content.y1+5);lv_refr_now(display);assert(ctx.readout_point==2);}
  // Several moves within one frame apply only the latest position.
  touch_at(content.x1+width/4,content.y1+5);touch_at(content.x2,content.y1+5);
  assert(ctx.readout_point==2&&"Moves between refreshes must not update the readout");
  lv_refr_now(display);
  assert(ctx.readout_point==4&&strcmp(ctx.readout_value_text,"80")==0&&strcmp(value_unit::unit_text(ctx.readout_value_label),"%")==0);
  // The press stays with the graph outside its bounds and never scrolls.
  touch_at(SCREEN_WIDTH-1,SCREEN_HEIGHT-1);lv_refr_now(display);
  assert(ctx.readout.active()&&ctx.readout_point==4&&lv_obj_get_scroll_y(ctx.body_box)==0&&lv_obj_get_scroll_y(card)==0&&lv_obj_get_scroll_x(card)==0);
  touch_release();
  assert(!ctx.readout.active()&&ctx.readout_kind==kReadoutNone&&!shown(ctx.readout_value_label)&&!shown(ctx.readout_time_label)&&"Release hides the readout immediately");
  assert(!shown(ctx.value_box)&&lv_obj_get_style_bg_opa(ctx.value_box,LV_PART_MAIN)==LV_OPA_TRANSP&&lv_obj_get_style_y(ctx.value_box,LV_PART_MAIN)==popup_layout::kValueY-kContentLiftY&&"Release restores the editor band");
  lv_refr_now(display);assert(!white_at(pixels,cursor_x,content.y2-2)&&"The cursor disappears with the release");
  assert(lv_display_get_event_count(display)==display_events&&"The refresh hook exists only while a finger is down");
  // A tap is released before any frame shows a readout.
  touch_at(content.x1+10,content.y1+10);touch_release();lv_refr_now(display);
  assert(ctx.readout_kind==kReadoutNone&&!shown(ctx.readout_value_label)&&!shown(ctx.value_box));
  // A line running below zero: a faint line at zero and its own label on
  // the zero row, left like the maximum's (user 2026-10-27); gone again
  // with a range above zero.
  history_values={-60,60,100,-20,80};load_kind("number");
  const int32_t zero_height=lv_obj_get_content_height(ctx.chart),zero_gap=lv_font_get_line_height(popup_layout::font20());
  const int32_t zero_row=area_graph::zero_row(ctx.chart,0,zero_height,zero_gap);
  // A small graph (the 480x480 editors' 40 px) has no room for a third label.
  if(zero_height>=4*zero_gap)assert(zero_row>0&&"Room for the zero line");
  assert(shown(ctx.y_zero_label)==(zero_row>0)&&"The zero line and its label come together");
  if(zero_row>0){
   assert(lv_obj_get_y(ctx.y_zero_label)==zero_row&&lv_obj_get_x(ctx.y_zero_label)==kGraphInset&&"The zero label sits on the zero line");
   assert(lv_label_get_text(ctx.y_zero_label)[0]=='0'&&strcmp(value_unit::unit_text(ctx.y_zero_label),"%")==0&&"The zero label shows 0 and the unit");
   lv_point_t top;lv_chart_get_point_pos_by_id(ctx.chart,ctx.series,2,&top);lv_area_t chart_area;lv_obj_get_coords(ctx.chart,&chart_area);
   const int x=chart_area.x1+top.x+2,y=chart_area.y1+lv_obj_get_style_pad_top(ctx.chart,LV_PART_MAIN)+zero_row;
   const int lift=int(pixels[y*SCREEN_WIDTH+x]&0xff)-int(pixels[(y+2)*SCREEN_WIDTH+x]&0xff);
   if(lift<4||lift>32)std::cerr<<"zero line lift "<<lift<<std::endl;
   assert(lift>=4&&lift<=32&&"A faint line at zero over the area");
  }
  history_values={20,60,100,40,80};load_kind("number");
  assert(!shown(ctx.y_zero_label)&&"No zero label above zero");
  // Time editors have no graph; the same area never starts a readout.
  load_kind("time");touch_at(content.x1+width/2,content.y1+ctx.chart_height/2);lv_refr_now(display);
  assert(ctx.readout_kind==kReadoutNone&&!shown(ctx.readout_value_label));touch_release();
  // Select: the touched segment's state and time range; the bar accepts
  // touches slightly above it.
  load_kind("select");
  lv_area_t bar;lv_obj_get_coords(ctx.binary_timeline,&bar);const int bar_width=lv_area_get_width(&bar);
  touch_at(bar.x1+bar_width/8,bar.y1-kTimelineTouchSlop/2);lv_refr_now(display);
  assert(ctx.readout_kind==kReadoutTimeline&&strcmp(ctx.readout_value_text,"Home")==0);
  assert(ctx.readout_from==1788768000ULL&&ctx.readout_to==1788768000ULL+43200ULL&&"The whole segment's range is shown");
  assert(strstr(ctx.readout_time_text,popup_graph_readout::kRangeSeparator)&&"Segments read as a time range");
  assert(white_at(pixels,bar.x1+ctx.readout_x,bar.y1+kBinaryTimelineHeight/2)&&"A thin white line marks the touched time");
  const int first_x=ctx.readout_x;touch_at(bar.x1+bar_width/4,bar.y1+2);lv_refr_now(display);
  assert(ctx.readout_x!=first_x&&ctx.readout_from==1788768000ULL&&strcmp(ctx.readout_value_text,"Home")==0);
  touch_at(bar.x1+bar_width*7/8,bar.y1+2);lv_refr_now(display);
  assert(strcmp(ctx.readout_value_text,"Office")==0&&ctx.readout_from==1788768000ULL+43200ULL&&ctx.readout_to==1788854400ULL);
  touch_release();assert(!shown(ctx.readout_value_label)&&!shown(ctx.value_box));lv_refr_now(display);
  assert(!white_at(pixels,bar.x1+bar_width*7/8,bar.y1+kBinaryTimelineHeight/2));
  // Binary Sensors read the state the bar draws, including gaps between
  // segments, which are drawn in the unavailable color.
  const auto bins=ctx.binary_timeline_bins;ctx.binary_mode=true;ctx.binary_timeline_bins={0,1,3,2};lv_obj_invalidate(ctx.binary_timeline);
  touch_at(bar.x1+bar_width*3/8,bar.y1+2);lv_refr_now(display);
  assert(strcmp(ctx.readout_value_text,"On")==0&&ctx.readout_from==1788768000ULL+21600ULL&&ctx.readout_to==1788768000ULL+43200ULL);
  touch_at(bar.x1+bar_width*5/8,bar.y1+2);lv_refr_now(display);assert(strcmp(ctx.readout_value_text,"Unavailable")==0);
  ctx.binary_timeline_bins.clear();
  SensorPopupContext::BinarySegment on,off;on.start=1788768000ULL;on.end=on.start+21600ULL;on.state=1;off.start=on.start+43200ULL;off.end=1788854400ULL;off.state=0;
  ctx.binary_segments={on,off};
  touch_at(bar.x1+bar_width/8,bar.y1+2);lv_refr_now(display);assert(strcmp(ctx.readout_value_text,"On")==0&&ctx.readout_to==on.end);
  touch_at(bar.x1+bar_width*3/8,bar.y1+2);lv_refr_now(display);
  assert(strcmp(ctx.readout_value_text,"Unavailable")==0&&ctx.readout_from==on.end&&ctx.readout_to==off.start);
  touch_at(bar.x1+bar_width*7/8,bar.y1+2);lv_refr_now(display);assert(strcmp(ctx.readout_value_text,"Off")==0);
  touch_release();ctx.binary_segments.clear();ctx.binary_timeline_bins=bins;ctx.binary_mode=false;
 }
 g_sensor_popup_ctx=&ctx;SensorPopupInit init;init.editable=true;init.entity_id="test.entity";init.value="32";init.unit="%";
 auto open=[&](){const bool cached=reusable_sensor_body(&ctx,init);const int before=requests,layouts=history_layout_calls,opening_layouts=opening_layout_calls;show_sensor_popup(init);assert(opening_layout_calls==opening_layouts&&"Opening must not force a whole-screen layout before its first frame");assert(popup_open_pending(ctx.card)&&PopupFirstFrame::any_pending()&&g_sensor_open_pending&&requests==before&&history_layout_calls==layouts);assert(shown(ctx.body_box)==cached&&"Matching cached content must be visible in the first frame");finish_sensor_popup_open();assert(g_sensor_open_pending&&requests==before);lv_refr_now(display);process_popup_open();assert(!g_sensor_open_pending&&g_sensor_first_frame.pending()&&shown(ctx.body_box));lv_refr_now(display);};
 auto open_and_load=[&](){open();apply_history_payload(&ctx,payload().c_str());assert(ctx.history_loaded);};
 for(const char*kind:{"number","select","time"}){
  haBridgeConfig.payload=kind;open_and_load();
  // The Bridge answers editable histories for 24 hours and 7 days only.
  assert(!shown(ctx.range_hours_btn)&&lv_obj_get_width(ctx.range_row)==kRangeButtonWidth*2+kRangeButtonGap&&"Editable histories offer no 6H");
  const auto children=lv_obj_get_child_count(ctx.binary_activity_viewport);const auto count=ctx.binary_activity.size();const int requested=requests,layouts=history_layout_calls;
  for(int i=0;i<20;++i){hide_sensor_popup();show_sensor_popup(init);assert(requests==requested&&ctx.binary_activity.size()==count&&lv_obj_get_child_count(ctx.binary_activity_viewport)==children&&history_layout_calls==layouts);assert(shown(ctx.chart_wrap)==(ctx.editable_kind=="number"));assert(PopupFirstFrame::any_pending());hide_sensor_popup();assert(!PopupFirstFrame::any_pending());}
  haBridgeConfig.payload=String(kind)+"|state_changed";open();assert(requests==requested+1&&ctx.binary_activity.size()==count);
  haBridgeConfig.payload=String(kind)+"|state_changed_again";apply_history_payload(&ctx,payload().c_str());hide_sensor_popup();open();assert(requests==requested+2&&"A response to an old state must not mark the current state fresh");
  open_and_load();ticks+=60000;int before=requests;hide_sensor_popup();open();assert(requests==before+1&&ctx.binary_activity.size()==count);
  open_and_load();ctx.state_history_refresh_pending=true;before=requests;hide_sensor_popup();open();assert(requests==before+1);
  open_and_load();configManager.cfg.language="de";open();assert(ctx.binary_activity.empty());configManager.cfg.language="en";
  open_and_load();ctx.history_range=SensorHistoryRange::Day7;open();assert(ctx.binary_activity.empty());
  open_and_load();ctx.unit="changed";init.unit="changed";open();assert(ctx.binary_activity.empty()&&"Live metadata must not relabel the cached history");init.unit="%";
  open_and_load();ctx.editable_kind="date";haBridgeConfig.payload="date";open();assert(ctx.binary_activity.empty()&&"History belongs to the rendered kind, not subsequently changed live metadata");haBridgeConfig.payload=kind;
  open_and_load();init.entity_id="other.entity";open();assert(ctx.binary_activity.empty());init.entity_id="test.entity";
 }
 // Numeric Sensor history uses the same resident graph on every warm opening.
 hide_sensor_popup();init.editable=false;init.entity_id="sensor.temperature";init.unit="C";
 open();lv_chart_set_value_by_id(ctx.chart,ctx.series,0,123);
 const auto* sensor_graph=ctx.chart;const int sensor_layouts=history_layout_calls;
 for(int i=0;i<20;++i){hide_sensor_popup();open();assert(ctx.chart==sensor_graph&&shown(ctx.value_box)&&shown(ctx.chart_wrap));assert(lv_chart_get_y_array(ctx.chart,ctx.series)[0]==123&&"Warm Sensor opens must not clear the cached graph");assert(history_layout_calls==sensor_layouts);}
 init.entity_id="sensor.other";open();assert(lv_chart_get_y_array(ctx.chart,ctx.series)[0]==LV_CHART_POINT_NONE&&"A different entity must not inherit the previous graph");
 assert(shown(ctx.range_hours_btn)&&shown(ctx.range_hour_btn)&&shown(ctx.range_month_btn)&&lv_obj_get_width(ctx.range_row)==kRangeButtonWidth*5+kRangeButtonGap*4&&"Numeric graphs offer 30D 7D 24H 6H 1H");
 {
  // Numeric Sensors read exact history values in the old value row. Large
  // spans are stored as rounded integers in the chart itself.
  ctx.decimals=2;apply_history_payload(&ctx,R"({"entity_id":"sensor.other","hours":24,"period_minutes":5,"unit":"C","values":[21.5,null,22.25,1234.56]})");
  assert(ctx.readout_kind==kReadoutChart&&ctx.readout_point==3&&ctx.readout_latest&&shown(ctx.readout_value_label)&&strcmp(ctx.readout_value_text,"1234.56")==0&&strcmp(value_unit::unit_text(ctx.readout_value_label),"C")==0&&"New history shows the newest point without a touch");
  lv_obj_update_layout(card);lv_refr_now(display);
  lv_area_t content,wrap;lv_obj_get_content_coords(ctx.chart,&content);lv_obj_get_coords(ctx.chart_wrap,&wrap);const int width=lv_area_get_width(&content);
  // Issue #139: before a touch only the newest point's dot, no cursor line.
  assert(!ctx.readout_touched&&!white_at(pixels,wrap.x1+ctx.readout_x,content.y2-2)&&"No cursor line before the graph is touched");
  touch_at(content.x2-1,content.y1+4);lv_refr_now(display);
  assert(ctx.readout_point==3&&strcmp(ctx.readout_value_text,"1234.56")==0&&strcmp(value_unit::unit_text(ctx.readout_value_label),"C")==0&&"Readouts use exact history values");
  assert(ctx.readout_touched&&white_at(pixels,wrap.x1+ctx.readout_x,content.y2-2)&&"A touch on the point already shown brings the cursor line");
  assert(shown(ctx.value_box)&&lv_obj_get_style_bg_opa(ctx.value_box,LV_PART_MAIN)==LV_OPA_TRANSP&&lv_obj_get_style_y(ctx.value_box,LV_PART_MAIN)==popup_layout::kValueY-kContentLiftY);
  touch_at(content.x1+width/3,content.y1+4);lv_refr_now(display);
  assert(ctx.readout_point==1&&strcmp(ctx.readout_value_text,"21.50")==0&&strcmp(value_unit::unit_text(ctx.readout_value_label),"C")==0);
  // A sensor keeps its value until it reports the next one, so its curve is a
  // staircase; the dot jumped from step to step (user 2026-12-23). It glides
  // over them, stays on a smooth curve and is exactly on the curve at rest.
  {
   auto graph=[&](bool stairs){String json=R"({"entity_id":"sensor.other","hours":24,"period_minutes":5,"unit":"C","values":[)";
    for(int i=0;i<288;++i)json+=(i?",":"")+std::to_string(20.0+(stairs?i/16*16:i)*0.01);
    json+="]}";touch_release();apply_history_payload(&ctx,json.c_str());lv_obj_update_layout(card);lv_refr_now(display);
    lv_obj_get_content_coords(ctx.chart,&content);lv_obj_get_coords(ctx.chart_wrap,&wrap);};
   auto frame=[&](int x){lv_tick_inc(18);touch_at(x,content.y1+4);lv_refr_now(display);
    assert(wrap.x1+ctx.readout_x==x&&ctx.readout_y>=ctx.readout_top&&ctx.readout_y<=ctx.readout_bottom+1);};
   const int32_t rows=lv_area_get_height(&content);const double step=rows/17.0;
   for(int pixels_a_frame:{1,SCREEN_WIDTH/160}){
    graph(true);const int from=content.x1+content.x2/8;frame(from);
    assert(ctx.readout_y==ctx.readout_curve_y&&"A new touch starts on the curve");
    int32_t dot=ctx.readout_y,curve=ctx.readout_curve_y;int dot_jump=0,curve_jump=0;
    int x=from;for(;x<content.x2-width/4;x+=pixels_a_frame){frame(x);
     dot_jump=std::max<int>(dot_jump,std::abs(ctx.readout_y-dot));curve_jump=std::max<int>(curve_jump,std::abs(ctx.readout_curve_y-curve));
     assert(std::abs(ctx.readout_y-ctx.readout_curve_y)<=step+1&&"The dot stays within a step of the curve");
     dot=ctx.readout_y;curve=ctx.readout_curve_y;}
    if(rows>150)assert(curve_jump>=step/2-1&&dot_jump<=curve_jump*0.6&&"The dot glides over the curve's steps");
    // A resting finger sends nothing new; the dot still goes on to the curve.
    while(ctx.readout_y==ctx.readout_curve_y&&x<content.x2-4)frame(++x);
    for(int i=0;i<25;++i){lv_tick_inc(18);lv_refr_now(display);}
    assert(ctx.readout_y==ctx.readout_curve_y&&"At rest the dot is exactly on the curve");
    // Lifted on the way, it goes the rest without the finger.
    for(int back=x;ctx.readout_y==ctx.readout_curve_y&&back>from;)frame(--back);
    touch_release();for(int i=0;i<12;++i){lv_tick_inc(18);lv_refr_now(display);}
    assert(!ctx.readout.active()&&ctx.readout_y==ctx.readout_curve_y&&lv_anim_get(&ctx,settle_readout_dot)==nullptr&&"After the release the dot arrives on the curve");
   }
   graph(false);for(int x=content.x1+30;x<content.x2-30;x+=SCREEN_WIDTH/80){frame(x);
    assert(std::abs(ctx.readout_y-ctx.readout_curve_y)<=1&&"On a smooth curve the dot does not fall behind");}
   // The finger's own points with the chip's time (touch_sample.h, Guition S3)
   // lead; elsewhere LVGL's, which drag_frames.h puts at the finger. The cursor
   // ends exactly at the last one.
   touch_release();
   const auto note=[&](int x,bool direct=true){touch_sample::note(x,content.y1+4,micros(),direct);};
   const int start=content.x1+width/4;note(start);touch_at(start,content.y1+4);lv_refr_now(display);
   assert(wrap.x1+ctx.readout_x==start);
   for(int i=1;i<=20;++i){ticks+=16;lv_tick_inc(16);note(start+i*3);touch_at(start+i,content.y1+4);lv_refr_now(display);
    assert(std::abs(wrap.x1+ctx.readout_x-(start+i*3))<=8&&"The cursor goes with the finger's own points");}
   for(int i=0;i<12;++i){ticks+=16;lv_tick_inc(16);lv_refr_now(display);}
   assert(wrap.x1+ctx.readout_x==start+60&&"At rest the line is at the finger's last point");
   touch_release();assert(wrap.x1+ctx.readout_x==start+60);
   note(start,false);touch_at(start,content.y1+4);lv_refr_now(display);
   for(int i=1;i<=20;++i){ticks+=16;lv_tick_inc(16);note(start+i*3,false);touch_at(start+i,content.y1+4);lv_refr_now(display);
    assert(wrap.x1+ctx.readout_x==start+i&&"Without the chip's time it goes with the place drag_frames.h gives");}
   touch_release();
   ticks+=1000;touch_at(start+30,content.y1+4);lv_refr_now(display);
   assert(wrap.x1+ctx.readout_x==start+30&&"An old point is not this touch's");
   touch_release();note(start+200);touch_at(start,content.y1+4);lv_refr_now(display);
   assert(wrap.x1+ctx.readout_x==start&&"Nor one of another place (an upright layout)");touch_release();ticks+=1000;
   // The old and the new place are one piece, so no picture shows two lines or none.
   lv_refr_now(display);display->render_mode=LV_DISPLAY_RENDER_MODE_PARTIAL;
   for(int way:{1,17,40,-60}){const int x=ctx.readout_x+way,old=ctx.readout_x;
    move_readout_cursor(&ctx,kReadoutChart,x,ctx.readout_y,ctx.readout_top,ctx.readout_bottom);
    assert(display->inv_p==1&&display->inv_areas[0].x1<=wrap.x1+std::min(x,old)-kReadoutDotSize/2&&display->inv_areas[0].x2>=wrap.x1+std::max(x,old)+kReadoutDotSize/2);
    display->inv_p=0;}
   {// Too wide for the draw buffer: two pieces, as before.
    lv_draw_buf_t*buffer=lv_display_get_buf_active(display);const auto bytes=buffer->data_size;buffer->data_size=4*60*lv_area_get_height(&wrap);
    move_readout_cursor(&ctx,kReadoutChart,ctx.readout_x+width/3,ctx.readout_y,ctx.readout_top,ctx.readout_bottom);
    assert(display->inv_p==2);display->inv_p=0;buffer->data_size=bytes;}
   display->render_mode=LV_DISPLAY_RENDER_MODE_FULL;lv_obj_invalidate(lv_screen_active());lv_refr_now(display);
   // Cleared on the way, nothing goes on moving.
   graph(true);for(int x=content.x1+40;x<content.x1+200;x+=3)frame(x);
   touch_release();clear_sensor_readout(&ctx);assert(lv_anim_get(&ctx,settle_readout_dot)==nullptr);
   apply_history_payload(&ctx,R"({"entity_id":"sensor.other","hours":24,"period_minutes":5,"unit":"C","values":[21.5,null,22.25,1234.56]})");
   lv_obj_update_layout(card);lv_refr_now(display);lv_obj_get_content_coords(ctx.chart,&content);
   touch_at(content.x1+width/3,content.y1+4);lv_refr_now(display);assert(ctx.readout_point==1&&ctx.readout_y==ctx.readout_curve_y);
  }
  // Release keeps the readout where the finger left it, also with new data.
  touch_release();
  assert(!ctx.readout.active()&&ctx.readout_kind==kReadoutChart&&ctx.readout_point==1&&!ctx.readout_latest&&shown(ctx.readout_value_label)&&"Release keeps the Sensor readout");
  lv_refr_now(display);assert(white_at(pixels,wrap.x1+ctx.readout_x,content.y2-2)&&"The cursor stays after release");
  apply_history_payload(&ctx,R"({"entity_id":"sensor.other","hours":24,"period_minutes":5,"unit":"C","values":[21.5,null,22.25,1300]})");
  assert(ctx.readout_point==1&&strcmp(ctx.readout_value_text,"21.50")==0&&strcmp(value_unit::unit_text(ctx.readout_value_label),"C")==0&&!ctx.readout_latest&&"New history keeps the position the finger left");
  // Dragging to the newest point follows new data again.
  touch_at(content.x1+width/3,content.y1+4);touch_at(content.x2+20,content.y1+4);lv_refr_now(display);touch_release();
  assert(ctx.readout_point==3&&ctx.readout_latest);
  apply_history_payload(&ctx,R"({"entity_id":"sensor.other","hours":24,"period_minutes":5,"unit":"C","values":[21.5,22,23,24,25.5]})");
  assert(ctx.readout_point==4&&strcmp(ctx.readout_value_text,"25.50")==0&&strcmp(value_unit::unit_text(ctx.readout_value_label),"C")==0&&"The newest point follows new history");
  // A range change starts at the newest point of the new range.
  touch_at(content.x1+10,content.y1+4);touch_release();assert(ctx.readout_point==0&&!ctx.readout_latest&&"A tap reads its point at once and keeps it");
  lv_obj_send_event(ctx.range_week_btn,LV_EVENT_CLICKED,nullptr);
  assert(ctx.history_range==SensorHistoryRange::Day7&&ctx.readout_kind==kReadoutNone&&ctx.readout_latest&&!shown(ctx.readout_value_label));
  apply_history_payload(&ctx,R"({"entity_id":"sensor.other","hours":168,"period_minutes":35,"unit":"C","values":[20,null,19.25]})");
  assert(ctx.readout_point==2&&strcmp(ctx.readout_value_text,"19.25")==0&&strcmp(value_unit::unit_text(ctx.readout_value_label),"C")==0&&ctx.readout_latest);
  // 6H takes only its own answer, in minutes.
  lv_obj_send_event(ctx.range_hours_btn,LV_EVENT_CLICKED,nullptr);assert(ctx.history_range==SensorHistoryRange::Hours6&&ctx.readout_kind==kReadoutNone);
  apply_history_payload(&ctx,R"({"entity_id":"sensor.other","hours":24,"period_minutes":5,"unit":"C","values":[1,2]})");assert(ctx.readout_kind==kReadoutNone&&"6H ignores a day");
  apply_history_payload(&ctx,R"({"entity_id":"sensor.other","hours":6,"period_minutes":1,"unit":"C","values":[1,2,3]})");
  assert(ctx.readout_point==2&&strcmp(ctx.readout_value_text,"3.00")==0&&ctx.readout_latest&&"6H shows its newest point");
  lv_obj_send_event(ctx.range_day_btn,LV_EVENT_CLICKED,nullptr);assert(ctx.history_range==SensorHistoryRange::Day24&&ctx.readout_kind==kReadoutNone);
  apply_history_payload(&ctx,R"({"entity_id":"sensor.other","hours":24,"period_minutes":5,"unit":"C","values":[21.5,null,22.25,1234.56]})");
  touch_at(content.x1+width/3,content.y1+4);lv_refr_now(display);
  hide_sensor_popup();assert(!ctx.readout.active()&&!shown(ctx.readout_value_label)&&ctx.readout_kind==kReadoutNone&&ctx.readout_latest&&"Hiding the popup ends the readout");
  touch_release();open();
 }
 hide_sensor_popup();g_sensor_popup_ctx=nullptr;
 // Existing textual and numeric Sensor modes must still restore their own UI.
 ctx.editable=false;ctx.state_history_mode=true;layout_editable_history(&ctx);clear_binary_history(&ctx);axes(true);assert(!shown(ctx.chart_wrap)&&shown(ctx.binary_timeline));
 {
  // Text and Binary Sensors keep their timeline readout the same way.
  // As apply_init_to_context() shows it for textual and binary states.
  lv_obj_remove_flag(card,LV_OBJ_FLAG_HIDDEN);lv_obj_remove_flag(ctx.binary_body,LV_OBJ_FLAG_HIDDEN);
  ctx.binary_range_start=1788768000ULL;ctx.binary_range_end=1788854400ULL;ctx.state_history_palette={"Home","Office"};ctx.binary_timeline_bins={0,0,1,1};
  refresh_sensor_readout(&ctx);
  assert(ctx.readout_kind==kReadoutTimeline&&strcmp(ctx.readout_value_text,"Office")==0&&ctx.readout_to==ctx.binary_range_end&&"The timeline opens on the newest segment");
  lv_area_t bar;lv_obj_get_coords(ctx.binary_timeline,&bar);const int bar_width=lv_area_get_width(&bar);
  touch_at(bar.x1+bar_width/8,bar.y1+2);lv_refr_now(display);touch_release();
  assert(ctx.readout_kind==kReadoutTimeline&&strcmp(ctx.readout_value_text,"Home")==0&&!ctx.readout_latest&&"Release keeps the touched segment");
  ctx.binary_timeline_bins={1,0,0,0};refresh_sensor_readout(&ctx);
  assert(strcmp(ctx.readout_value_text,"Office")==0&&ctx.readout_x<bar_width/4&&"New states keep the position the finger left");
  touch_at(bar.x2-1,bar.y1+2);lv_refr_now(display);touch_release();assert(ctx.readout_latest);
  ctx.binary_timeline_bins={1,1,1,0};refresh_sensor_readout(&ctx);
  assert(strcmp(ctx.readout_value_text,"Home")==0&&ctx.readout_to==ctx.binary_range_end&&"The newest segment follows new states");
  clear_binary_history(&ctx);assert(ctx.readout_kind==kReadoutNone&&!shown(ctx.readout_value_label)&&"Cleared history takes the readout along");
  ctx.readout.cancel();lv_obj_add_flag(card,LV_OBJ_FLAG_HIDDEN);
 }
 ctx.state_history_mode=false;layout_editable_history(&ctx);assert(shown(ctx.chart_wrap));
 lv_deinit();std::cout<<"History lifecycle "<<SCREEN_WIDTH<<"x"<<SCREEN_HEIGHT<<": repeated modes, real payloads, rendered graph, ranges, empty/error/recovery and stable sections passed\\n";
}
`;
const source = path.join(out,'test.cpp');fs.writeFileSync(source,cpp);
const layouts=[['square',480,480,'DEVICE_LAYOUT_480X480'],['wide',1024,600,'DEVICE_LAYOUT_1024X600'],['ws8',1280,800,''],['portrait',720,1280,''],['base',720,720,''],['landscape',1280,720,''],['compact-wide',800,480,'DEVICE_LAYOUT_480X480'],['tall',480,800,'DEVICE_LAYOUT_480X480']];
const selection=read('src/devices/device_select.h');
for(const device of deviceCatalog.profiles){
 const dir=`src/devices/${device.metadataDeviceKey}`;
 const header=fs.existsSync(path.join(root,dir,'profile.h'))?`${dir}/profile.h`:`${dir}/device_${device.metadataDeviceKey}.h`;
 const dimensions=read(header).match(/kProfile\s*\{\s*"[^"]*",\s*(?:"[^"]*"|\w+),\s*(\d+),\s*(\d+),/);
 assert(dimensions,`${device.buildProfile}: profile dimensions must be checked`);
 const define=['DEVICE_LAYOUT_480X480','DEVICE_LAYOUT_1024X600'].find(name=>{
  const end=selection.indexOf(`#define ${name}\n`);
  return selection.slice(selection.lastIndexOf('#if ',end),end).includes(`defined(${device.define})`);
 })||'';
 const covered=layouts.find(([,width,height,layout])=>width===Number(dimensions[1])&&height===Number(dimensions[2])&&layout===define);
 assert(covered,`${device.buildProfile}: actual dimensions and layout must have native coverage`);
 console.log(`${device.buildProfile}: ${covered[0]} (${dimensions[1]}x${dimensions[2]})`);
}
for(const [profile,width,height,define] of layouts){
 const binary=path.join(out,profile+(process.platform==='win32'?'.exe':''));
 let result=spawnSync(host.cxx,[...host.flags,'-std=c++17','-Wno-deprecated-declarations','-I',root,'-I',jsonInclude,'-DSCREEN_WIDTH='+width,'-DSCREEN_HEIGHT='+height,...(define?['-D'+define]:[]),source,path.join(root,'src/ui/popups/popup_open.cpp'),'-I',out,host.archive,'-o',binary],{encoding:'utf8'});
 assert.equal(result.status,0,result.stdout+result.stderr);
 result=spawnSync(binary,[path.join(out,profile)],{encoding:'utf8',timeout:45000});assert.equal(result.status,0,profile+': '+result.stdout+result.stderr);
 fs.writeFileSync(path.join(out,profile+'.log'),result.stdout+result.stderr);
}
console.log('History replies and popup reuse: every device layout, full Activity height, scrolling row coverage, stable ranges and unavailable recovery passed.');
