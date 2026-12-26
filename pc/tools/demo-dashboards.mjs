// The demo's dashboards, one Web Admin export (version 3) per screen size,
// for the demo home of web/house.js: a family house with a Home page, the
// head bar pages Lights, Climate and House and the folders Scenes, Garden,
// Security and Garage. Places are those of the head bar layout of each size
// (grid_layout.h): 6 x 4 cells at 1280 x 800, 5 x 3 at 1280 x 720 and
// 1024 x 600, 4 x 3 at 800 x 480, 3 x 3 on the square screens and 3 x 5.5
// upright at 480 x 800. The tiles follow the docs dashboard
// (ha-dummy-sim/doku/doku-config.mjs); the Home page shows the power flow
// where the docs show a camera, which is in the Garden folder, the door's in
// Security (web/pictures.js draws their pictures).
//
//   node tools/demo-dashboards.mjs [builds folder, default build]
// writes build/web-<w>x<h>/demo.json for every size that has a build.
import fs from 'node:fs';
import path from 'node:path';

const BUILDS = path.resolve(process.argv[2] || 'build');

// Every field the Web Admin exports, with its defaults.
const BASE = {
  type: 0, view_id: 0, title: '', icon_name: '', icon_disc: 0, icon_glow: 1, icon_colors: '', bg_color: 0,
  background_opacity: 255, col: 0, row: 0, span_w: 1, span_h: 1, sensor_entity: '', sensor_unit: '',
  sensor_decimals: -1, sensor_value_font: 0, sensor_display_mode: 0, sensor_gauge_min: 0, sensor_gauge_max: 100,
  sensor_gauge_arc: 100, sensor_gauge_size: 350, sensor_gauge_y_offset: 12, sensor_value_y_offset: 0,
  sensor_graph_height: 60, image_slideshow_sec: 10, scene_alias: '', key_macro: '', key_code: 0, key_modifier: 0,
  popup_open_mode: 1, switch_style: 0, navigate_target: 0, folder_empty: false,
};
const FILL = 'v2\n\nfill 20';
const fill = (rgb) => `v2\n${rgb}\nfill 20`;
const tint = (rgb) => `v2\n${rgb}`;
const TRANSPARENT = 0x1000000;

let nextId = 1;
const tile = (type, fields) => ({ ...BASE, type, view_id: nextId++, ...fields });
const light = (title, entity, extra = {}) => tile(5, { title, sensor_entity: entity, icon_colors: FILL, sensor_decimals: 3,
  switch_style: 3, ...extra });
const sensor = (title, entity, unit, icon, extra = {}) => tile(1, { title, sensor_entity: entity, sensor_unit: unit,
  icon_name: icon, sensor_decimals: unit === '°C' ? 1 : 0, ...extra });
const binary = (title, entity, icon = '') => tile(20, { title, sensor_entity: entity, icon_colors: FILL, icon_name: icon });
const cover = (title, entity, icon = '') => tile(19, { title, sensor_entity: entity, icon_colors: FILL, icon_name: icon });
const folder = (title, icon, target, colors = '') => tile(4, { title, icon_name: icon, navigate_target: target,
  icon_colors: colors, popup_open_mode: 0 });
// The Web Admin carries a Scene tile's target in scene_alias (types/scene:
// the server stores a scene id in sensor_entity itself).
const scene = (title, icon, entity, colors = '') => tile(2, { title, icon_name: icon, scene_alias: entity, icon_colors: colors });
const waste = (title, entity, icon) => sensor(title, entity, '', icon, { icon_colors: 'v2\n\nis+ FFA726 Today' });
const heading = (text) => tile(10, { scene_alias: text, bg_color: TRANSPARENT, sensor_display_mode: 1,
  sensor_value_font: 1, sensor_gauge_max: 100 | (1 << 11) | (2 << 13), popup_open_mode: 0 });
const thermostat = (title, entity) => tile(17, { title, sensor_entity: entity, sensor_display_mode: 1, sensor_gauge_min: 4 });
const clock = () => tile(9, { bg_color: TRANSPARENT, sensor_display_mode: 1, sensor_decimals: 3, sensor_gauge_min: 2,
  sensor_gauge_max: 6 | (1 << 8) | (1 << 13), key_code: 40, key_modifier: 20 });
const weather = () => tile(12, { title: 'Home', sensor_entity: 'weather.home', icon_colors: FILL });
// With the volume and the menu (on/off, stop, shuffle, repeat) on the tile
// (tile_config.h kMediaVolumeBit, kMediaMoreBit).
const media = () => tile(15, { title: 'Living room', sensor_entity: 'media_player.living_room', icon_colors: 'v2\n\ncover icon tile=17',
  key_code: 3 });
const camera = (title, entity, icon) => tile(18, { title, sensor_entity: entity, icon_name: icon, sensor_display_mode: 1,
  sensor_decimals: 0, key_code: 20, key_modifier: 0 });
const powerFlow = () => tile(28, { title: 'Power flow', key_code: 0,
  flow_entities: ['sensor.pv_power', 'sensor.grid_power', 'sensor.battery_power', 'sensor.battery_level', 'sensor.house_power'].join('\n') });
const lock = (title, entity) => tile(24, { title, sensor_entity: entity });
// A Sensor tile with its day as a graph, or a look (sensor_look.h).
const graph = (title, entity, unit, icon, color) => sensor(title, entity, unit, icon,
  { sensor_display_mode: 2, icon_colors: tint(color) });
const look = (title, entity, unit, icon, mode, color) => sensor(title, entity, unit, icon,
  { sensor_display_mode: mode, icon_colors: tint(color) });
// An Energy tile with today's bars from the Energy dashboard (an energy
// source or a total of the Bridge, energy_meta).
const energyBars = (title, id, icon, color) => tile(14, { title, sensor_entity: id, icon_name: icon, sensor_unit: 'kWh',
  sensor_decimals: 1, sensor_display_mode: 2, icon_colors: tint(color) });
// A Timer tile that starts a timer of its length (timer_preset.h: seconds in
// sensor_gauge_min), named like the tile.
const timer = (title, seconds) => tile(30, { title, sensor_gauge_min: seconds });
const alarm = (title, entity) => tile(25, { title, sensor_entity: entity });

// The tiles every size draws from; each call makes a new tile.
const T = {
  door: () => binary('Front door', 'binary_sensor.front_door'),
  indoor: () => sensor('Indoor', 'sensor.living_room_temperature', '°C', 'thermometer', { icon_colors: tint('FF7043') }),
  humidity: () => sensor('Humidity', 'sensor.living_room_humidity', '%', 'water-percent', { icon_colors: tint('42A5F5') }),
  solar: () => sensor('Solar', 'sensor.pv_power', 'W', 'solar-power', { icon_colors: fill('FFCA28') }),
  outside: () => sensor('Outside', 'sensor.outdoor_temperature', '°C', 'thermometer', { icon_colors: fill('FF7043') }),
  battery: () => sensor('Battery', 'sensor.home_battery', '%', 'battery-80', { icon_colors: fill('66BB6A') }),
  living: () => light('Living room', 'light.living_room'),
  kitchen: () => light('Kitchen', 'light.kitchen'),
  coffee: () => light('Coffee', 'switch.coffee_machine', { icon_name: 'coffee-maker' }),
  blinds: (h = 1) => cover('Blinds', 'cover.living_room_blinds'),
  scenes: () => folder('Scenes', 'palette', 4, fill('AB47BC')),
  garden: () => folder('Garden', 'flower', 5, fill('66BB6A')),
  security: () => folder('Security', 'shield-home', 6, fill('EF5350')),
  garage: () => folder('Garage', 'garage', 7, fill('5C6BC0')),
  washer: () => sensor('Washer', 'sensor.washing_machine_progress', '%', 'washing-machine', { icon_colors: fill('29B6F6') }),
  dryer: () => sensor('Dryer', 'sensor.dryer_progress', '%', 'tumble-dryer', { icon_colors: tint('AB47BC') }),
  dishwasher: () => sensor('Dishwasher', 'sensor.dishwasher_remaining', 'min', 'dishwasher', { icon_colors: tint('26C6DA') }),
  hotWater: () => tile(21, { title: 'Hot water', sensor_entity: 'number.hot_water_temperature', icon_name: 'water-boiler' }),
  vacuum: () => tile(22, { title: 'Vacuum', sensor_entity: 'select.robot_vacuum_mode', icon_name: 'robot-vacuum' }),
  frontLock: () => lock('Front door', 'lock.front_door'),
  alarmHome: () => alarm('Alarm system', 'alarm_control_panel.home'),
  residual: () => waste('Residual', 'sensor.waste_collection_residual', 'trash-can'),
  recycling: () => waste('Recycling', 'sensor.waste_collection_recycling', 'recycle'),
  paper: () => waste('Paper', 'sensor.waste_collection_paper', 'newspaper-variant-outline'),
};
const room = (slug, title, blind, blindIcon) => ({
  climate: () => thermostat(title, `climate.${slug}`),
  humidity: () => sensor('Humidity', `sensor.${slug}_humidity`, '%', 'water-percent'),
  blinds: () => cover(blind, `cover.${slug}_blinds`, blindIcon),
});
const ROOMS = [room('living_room', 'Living room', 'Terrace door', 'window-shutter'), room('bedroom', 'Bedroom', 'Curtains', 'curtains'),
  room('office', 'Office', 'Blinds', 'blinds-horizontal'), room('kids_room', 'Kids room', 'Roller shade', 'roller-shade')];
const LIGHTS = {
  ceiling: () => light('Ceiling', 'light.ceiling'), couch: () => light('Couch', 'light.couch'),
  floor: () => light('Floor lamp', 'light.floor_lamp'), strip: () => light('LED strip', 'light.led_strip'),
  hallway: () => light('Hallway', 'light.hallway'), kitchen: () => light('Kitchen', 'light.kitchen'),
  dining: () => light('Dining', 'light.dining'), bedroom: () => light('Bedroom', 'light.bedroom'),
  kids: () => light('Kids room', 'light.kids_room'), bathroom: () => light('Bathroom', 'light.bathroom'),
  terrace: () => light('Terrace', 'light.terrace'), porch: () => light('Porch', 'light.porch'),
  path: () => light('Garden path', 'light.garden_path'),
};
const SCENES = [['Movie night', 'movie-open', 'scene.movie_night', '7E57C2'], ['Dinner', 'silverware-fork-knife', 'scene.dinner', 'FFA726'],
  ['Relax', 'sofa', 'scene.relax', '26A69A'], ['Good night', 'weather-night', 'scene.good_night', '5C6BC0'],
  ['Away', 'home-export-outline', 'scene.away', 'EF5350'], ['Morning', 'weather-sunset-up', 'scene.morning', 'FFCA28']];

// The small formats (up to five columns) keep every tile of the Climate and
// Energy pages one cell wide: two cells there are half the screen.
const OUTSIDE_HALF = () => [T.outside(), sensor('Humidity', 'sensor.outdoor_humidity', '%', 'water-percent', { icon_colors: fill('42A5F5') }),
  sensor('CO2', 'sensor.living_room_co2', 'ppm', 'molecule-co2'), sensor('Wind', 'sensor.wind_speed', 'km/h', 'weather-windy')];
const climateRooms = (count) => ROOMS.slice(0, count).flatMap((r, i) => [[r.climate(), i, 0, 1, 1], [r.humidity(), i, 1, 1, 0.5],
  [r.blinds(), i, 1.5, 1, 1]]);
const ENERGY_CELLS = () => [
  graph('Solar', 'sensor.pv_power', 'W', 'solar-power', 'FFA726'), energyBars('Solar yield', 'solar_total', 'solar-power', 'FFA726'),
  graph('House', 'sensor.house_power', 'W', 'home-lightning-bolt', '26A69A'), energyBars('Consumption', 'consumption_total', 'home-lightning-bolt', '26A69A'),
  look('Battery', 'sensor.battery_level', '%', 'home-battery', 13, '66BB6A'), graph('Battery', 'sensor.battery_level', '%', 'home-battery', '66BB6A'),
  energyBars('Grid', 'grid_total', 'transmission-tower', '488FC2'), look('Outside', 'sensor.outdoor_temperature', '°C', 'thermometer', 5, 'FF7043'),
  graph('Outside', 'sensor.outdoor_temperature', '°C', 'thermometer', 'FF7043'), graph('Indoor', 'sensor.living_room_temperature', '°C', 'thermometer', 'FF7043'),
  graph('CO2', 'sensor.living_room_co2', 'ppm', 'molecule-co2', '66BB6A'), graph('Humidity', 'sensor.living_room_humidity', '%', 'water-percent', '42A5F5'),
  graph('Wind', 'sensor.wind_speed', 'km/h', 'weather-windy', '78909C'), graph('Office', 'sensor.office_temperature', '°C', 'thermometer', 'FF7043'),
  graph('Bedroom', 'sensor.bedroom_temperature', '°C', 'thermometer', 'FF7043')];
// The first cols x rows of them, row by row.
const energyGrid = (cols, rows, order) => {
  const cells = ENERGY_CELLS();
  return order.slice(0, cols * rows).map((i, n) => [cells[i], n % cols, Math.floor(n / cols), 1, 1]);
};

// Scene tiles of the Lights pages: SCENES[i] at a place, half height.
const lightScene = (i, col, row) => {
  const [title, icon, entity, color] = SCENES[i];
  return [scene(title, icon, entity, fill(color)), col, row, 1, 0.5];
};

// The folders' pages that are the same on every size: 1 x 1 tiles in rows.
function rows(make, cols) {
  return make.map((m, i) => [m(), i % cols, Math.floor(i / cols), 1, 1]);
}
function subpages(cols, rowsCount) {
  const scenes = rows(SCENES.map(([t, i, e, c]) => () => scene(t, i, e, fill(c))), cols);
  const garden = [[LIGHTS.path(), 0, 0, 1, 1], [light('Fountain', 'switch.fountain', { icon_name: 'fountain' }), 1, 0, 1, 1],
    [sensor('Soil', 'sensor.garden_soil_moisture', '%', 'sprout'), 2 % cols, cols > 2 ? 0 : 1, 1, 0.5],
    [T.outside(), 2 % cols, cols > 2 ? 0.5 : 1.5, 1, 0.5], [camera('Garden', 'camera.garden', 'cctv'), 0, cols > 2 ? 1 : 2, 2, 2]];
  const security = cols >= 3
    ? [[lock('Back door', 'lock.back_door'), 0, 0, 1, 1], [alarm('Garage alarm', 'alarm_control_panel.garage'), 1, 0, 2, 1],
      [camera('Front door', 'camera.front_door', 'doorbell-video'), 0, 1, 2, 2]]
    : [[lock('Back door', 'lock.back_door'), 0, 0, 1, 1], [alarm('Garage alarm', 'alarm_control_panel.garage'), 0, 1, 2, 1]];
  const garage = [[cover('Garage door', 'cover.garage_door'), 0, 0, 1, 1], [sensor('Car', 'sensor.car_battery', '%', 'car-electric'), 1, 0, 1, 1]];
  void rowsCount;
  return { 4: scenes, 5: garden, 6: security, 7: garage };
}

// ---- One layout per size ----

const SIZES = {
  '1280x800': { classic: [7, 5], pages: () => ({
    0: [[T.door(), 0, 0, 1, 0.5], [T.indoor(), 1, 0, 1, 0.5], [T.humidity(), 2, 0, 1, 0.5], [T.solar(), 3, 0, 1, 0.5],
      [weather(), 4, 0, 2, 2], [clock(), 0, 0.5, 2, 1], [T.living(), 2, 0.5, 1, 1], [T.kitchen(), 3, 0.5, 1, 1],
      [media(), 0, 2, 2, 2], [powerFlow(), 2, 2, 2, 2], [T.blinds(), 4, 2, 1, 1], [timer('Pasta', 600), 5, 2, 1, 1],
      [T.scenes(), 4, 3, 1, 1], [T.garden(), 5, 3, 1, 1]],
    8: [[graph('Solar', 'sensor.pv_power', 'W', 'solar-power', 'FFA726'), 0, 0, 2, 1], [graph('House', 'sensor.house_power', 'W', 'home-lightning-bolt', '26A69A'), 2, 0, 2, 1], [look('Battery', 'sensor.battery_level', '%', 'home-battery', 13, '66BB6A'), 4, 0, 1, 1], [look('Outside', 'sensor.outdoor_temperature', '°C', 'thermometer', 5, 'FF7043'), 5, 0, 1, 1], [energyBars('Solar yield', 'solar_total', 'solar-power', 'FFA726'), 0, 1, 2, 1], [energyBars('Grid', 'grid_total', 'transmission-tower', '488FC2'), 2, 1, 2, 1], [graph('Outside', 'sensor.outdoor_temperature', '°C', 'thermometer', 'FF7043'), 4, 1, 2, 1], [energyBars('Consumption', 'consumption_total', 'home-lightning-bolt', '26A69A'), 0, 2, 2, 1], [graph('Battery', 'sensor.battery_level', '%', 'home-battery', '66BB6A'), 2, 2, 2, 1], [graph('Living room CO2', 'sensor.living_room_co2', 'ppm', 'molecule-co2', '66BB6A'), 4, 2, 2, 1], [graph('Indoor', 'sensor.living_room_temperature', '°C', 'thermometer', 'FF7043'), 0, 3, 2, 1]],
    1: [[heading('Living room'), 0, 0, 2, 0.5], [LIGHTS.ceiling(), 0, 0.5, 1, 1], [LIGHTS.couch(), 1, 0.5, 1, 1],
      [heading('Hall'), 2.5, 0, 1, 0.5], [LIGHTS.hallway(), 2.5, 0.5, 1, 1],
      [heading('Kitchen'), 4, 0, 2, 0.5], [LIGHTS.kitchen(), 4, 0.5, 1, 1], [LIGHTS.dining(), 5, 0.5, 1, 1],
      [heading('Bedrooms'), 0, 2, 2, 0.5], [LIGHTS.bedroom(), 0, 2.5, 1, 1], [LIGHTS.kids(), 1, 2.5, 1, 1],
      [heading('Bath'), 2.5, 2, 1, 0.5], [LIGHTS.bathroom(), 2.5, 2.5, 1, 1],
      [heading('Outside'), 4, 2, 2, 0.5], [LIGHTS.terrace(), 4, 2.5, 1, 1], [LIGHTS.porch(), 5, 2.5, 1, 1],
      ...SCENES.map((_, i) => lightScene(i, i, 3.5))],
    2: ROOMS.flatMap((r, i) => [[r.climate(), i * 1.5, 0, 1.5, 1], [r.humidity(), i * 1.5, 1, 1.5, 0.5], [r.blinds(), i * 1.5, 2, 1.5, 1]]),
    3: [[T.frontLock(), 0, 0, 1, 1], [T.alarmHome(), 1, 0, 2, 1], [T.residual(), 0, 1.5, 1, 0.5], [T.recycling(), 1, 1.5, 1, 0.5],
      [T.paper(), 2, 1.5, 1, 0.5], [T.security(), 0, 2.5, 1, 1], [T.garage(), 1, 2.5, 1, 1], [T.hotWater(), 2, 2.5, 1, 1],
      [T.washer(), 4, 0, 1, 1], [T.vacuum(), 5, 0, 1, 1], [T.solar(), 4, 1.5, 1, 0.5], [T.battery(), 5, 1.5, 1, 0.5],
      [T.dryer(), 4, 2.5, 1, 1], [T.dishwasher(), 5, 2.5, 1, 1]],
    ...subpages(6, 4),
  }) },
  // 1280 x 720 and 1024 x 600: 5 x 3.
  wide: { pages: () => ({
    0: [[T.door(), 0, 0, 1, 0.5], [T.indoor(), 1, 0, 1, 0.5], [clock(), 0, 0.5, 2, 1], [powerFlow(), 0, 1.5, 2, 1.5],
      [T.solar(), 2, 0, 1, 0.5], [T.living(), 2, 0.5, 1, 1], [T.kitchen(), 2, 1.5, 1, 1], [T.blinds(), 2, 2.5, 1, 0.5],
      [weather(), 3, 0, 2, 2], [timer('Pasta', 600), 3, 2, 1, 1], [T.scenes(), 4, 2, 1, 0.5], [T.garden(), 4, 2.5, 1, 0.5]],
    8: energyGrid(5, 3, [0, 1, 2, 3, 4, 5, 6, 8, 10, 7, 9, 11, 12, 13, 14]),
    1: [[heading('Living room'), 0, 0, 3, 0.5], [LIGHTS.ceiling(), 0, 0.5, 1, 1], [LIGHTS.couch(), 1, 0.5, 1, 1], [LIGHTS.floor(), 2, 0.5, 1, 1],
      [heading('Kitchen'), 3, 0, 2, 0.5], [LIGHTS.kitchen(), 3, 0.5, 1, 1], [LIGHTS.dining(), 4, 0.5, 1, 1],
      [heading('Rooms'), 0, 1.5, 3, 0.5], [LIGHTS.bedroom(), 0, 2, 1, 1], [LIGHTS.kids(), 1, 2, 1, 1], [LIGHTS.bathroom(), 2, 2, 1, 1],
      [heading('Scenes'), 3, 1.5, 2, 0.5], lightScene(0, 3, 2), lightScene(1, 4, 2), lightScene(2, 3, 2.5), lightScene(3, 4, 2.5)],
    2: ROOMS.slice(0, 3).flatMap((r, i) => [[r.climate(), i * 1.5, 0, 1.5, 1], [r.humidity(), i * 1.5, 1, 1.5, 0.5],
      [r.blinds(), i * 1.5, 1.5, 1.5, 1]]),
    3: [[T.frontLock(), 0, 0, 1, 1], [T.alarmHome(), 1, 0, 2, 1], [T.washer(), 3, 0, 1, 1], [T.vacuum(), 4, 0, 1, 1],
      [T.residual(), 0, 1.5, 1, 0.5], [T.recycling(), 1, 1.5, 1, 0.5], [T.paper(), 2, 1.5, 1, 0.5], [T.solar(), 3, 1.5, 1, 0.5],
      [T.battery(), 4, 1.5, 1, 0.5], [T.security(), 0, 2, 1, 1], [T.garage(), 1, 2, 1, 1], [T.hotWater(), 2, 2, 1, 1],
      [T.dryer(), 3, 2, 1, 1], [T.dishwasher(), 4, 2, 1, 1]],
    ...subpages(5, 3),
  }) },
  '800x480': { classic: [5, 4], pages: () => ({
    0: [[T.door(), 0, 0, 1, 0.5], [T.indoor(), 1, 0, 1, 0.5], [clock(), 0, 0.5, 2, 1], [powerFlow(), 0, 1.5, 2, 1.5],
      [weather(), 2, 0, 2, 2], [T.living(), 2, 2, 1, 1], [T.scenes(), 3, 2, 1, 0.5], [T.garden(), 3, 2.5, 1, 0.5]],
    8: energyGrid(4, 3, [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11]),
    1: [[heading('Living room'), 0, 0, 2, 0.5], [LIGHTS.ceiling(), 0, 0.5, 1, 1], [LIGHTS.couch(), 1, 0.5, 1, 1],
      [heading('Kitchen'), 2, 0, 2, 0.5], [LIGHTS.kitchen(), 2, 0.5, 1, 1], [LIGHTS.dining(), 3, 0.5, 1, 1],
      [heading('Rooms'), 0, 1.5, 2, 0.5], [LIGHTS.bedroom(), 0, 2, 1, 1], [LIGHTS.kids(), 1, 2, 1, 1],
      [heading('Scenes'), 2, 1.5, 2, 0.5], lightScene(0, 2, 2), lightScene(1, 3, 2), lightScene(2, 2, 2.5), lightScene(3, 3, 2.5)],
    2: [...climateRooms(4), ...OUTSIDE_HALF().map((s, i) => [s, i, 2.5, 1, 0.5])],
    3: [[T.frontLock(), 0, 0, 1, 1], [T.alarmHome(), 1, 0, 2, 1], [T.washer(), 3, 0, 1, 1], [T.paper(), 0, 1.5, 1, 0.5],
      [T.recycling(), 1, 1.5, 1, 0.5], [T.solar(), 2, 1.5, 1, 0.5], [T.battery(), 3, 1.5, 1, 0.5], [T.security(), 0, 2, 1, 1],
      [T.garage(), 1, 2, 1, 1], [T.hotWater(), 2, 2, 1, 1], [T.dishwasher(), 3, 2, 1, 1]],
    ...subpages(4, 3),
  }) },
  // 720 x 720 and 480 x 480: 3 x 3 (the docs' small version for the 4B).
  square: { classic: [4, 4], pages: () => ({
    0: [[T.door(), 0, 0, 1, 0.5], [T.indoor(), 1, 0, 1, 0.5], [clock(), 0, 0.5, 2, 1], [powerFlow(), 0, 1.5, 2, 1.5],
      [T.living(), 2, 0, 1, 1], [T.kitchen(), 2, 1, 1, 1], [T.scenes(), 2, 2, 1, 0.5], [T.garden(), 2, 2.5, 1, 0.5]],
    8: energyGrid(3, 3, [0, 1, 4, 2, 3, 7, 8, 9, 10]),
    1: [[heading('Living room'), 0, 0, 3, 0.5], [LIGHTS.ceiling(), 0, 0.5, 1, 1], [LIGHTS.couch(), 1, 0.5, 1, 1], [LIGHTS.floor(), 2, 0.5, 1, 1],
      [heading('Kitchen'), 0, 1.5, 2, 0.5], [LIGHTS.kitchen(), 0, 2, 1, 1], [LIGHTS.dining(), 1, 2, 1, 1],
      [heading('Scenes'), 2, 1.5, 1, 0.5], lightScene(0, 2, 2), lightScene(3, 2, 2.5)],
    2: [...climateRooms(3), ...OUTSIDE_HALF().slice(0, 3).map((s, i) => [s, i, 2.5, 1, 0.5])],
    3: [[T.frontLock(), 0, 0, 1, 1], [T.alarmHome(), 1, 0, 2, 1], [T.paper(), 0, 1.5, 1.5, 0.5], [T.solar(), 1.5, 1.5, 1.5, 0.5],
      [T.security(), 0, 2, 1, 1], [T.washer(), 1, 2, 1, 1], [T.garage(), 2, 2, 1, 1]],
    ...subpages(3, 3),
  }) },
  // Upright, the head bar pages are folder tiles on Home: the upright layout
  // takes its pages from the turned head bar layout, which this screen does
  // not offer (grid_layout.h upright_ready).
  '480x800': { classic: [4, 6], noPages: true, pages: () => ({
    // The media player is two rows high (the import makes 1.5 into 2), so
    // the page folders stand in the right column.
    0: [[T.door(), 0, 0, 1, 0.5], [T.indoor(), 1, 0, 1, 0.5], [T.solar(), 2, 0, 1, 0.5], [clock(), 0, 0.5, 2, 1],
      [T.living(), 2, 0.5, 1, 1], [weather(), 0, 1.5, 2, 2], [T.kitchen(), 2, 1.5, 1, 1], [T.blinds(), 2, 2.5, 1, 0.5],
      [media(), 0, 3.5, 2, 2], [T.scenes(), 2, 3, 1, 0.5], [T.garden(), 2, 3.5, 1, 0.5],
      [folder('Lights', 'lightbulb-group', 1, fill('FFCA28')), 2, 4, 1, 0.5],
      [folder('Climate', 'thermostat', 2, fill('FF7043')), 2, 4.5, 1, 0.5], [folder('House', 'home-city', 3, fill('26A69A')), 2, 5, 1, 0.5]],
    1: [[heading('Living room'), 0, 0, 3, 0.5], [LIGHTS.ceiling(), 0, 0.5, 1, 1], [LIGHTS.couch(), 1, 0.5, 1, 1], [LIGHTS.floor(), 2, 0.5, 1, 1],
      [heading('Kitchen'), 0, 1.5, 3, 0.5], [LIGHTS.kitchen(), 0, 2, 1, 1], [LIGHTS.dining(), 1, 2, 1, 1], [LIGHTS.strip(), 2, 2, 1, 1],
      [heading('Outside'), 0, 3, 3, 0.5], [LIGHTS.terrace(), 0, 3.5, 1, 1], [LIGHTS.porch(), 1, 3.5, 1, 1], [LIGHTS.path(), 2, 3.5, 1, 1]],
    2: [...ROOMS.slice(0, 2).flatMap((r, i) => [[r.climate(), i * 1.5, 0, 1.5, 1], [r.humidity(), i * 1.5, 1, 1.5, 0.5],
      [r.blinds(), i * 1.5, 1.5, 1.5, 1]]), [ROOMS[2].climate(), 0, 2.5, 1.5, 1], [ROOMS[3].climate(), 1.5, 2.5, 1.5, 1],
      [T.outside(), 0, 3.5, 1, 0.5], [sensor('Humidity', 'sensor.outdoor_humidity', '%', 'water-percent', { icon_colors: fill('42A5F5') }), 1, 3.5, 1, 0.5],
      [sensor('CO2', 'sensor.living_room_co2', 'ppm', 'molecule-co2'), 2, 3.5, 1, 0.5]],
    3: [[T.frontLock(), 0, 0, 1, 1], [T.alarmHome(), 1, 0, 2, 1], [T.paper(), 0, 1.5, 1, 0.5], [T.recycling(), 1, 1.5, 1, 0.5],
      [T.residual(), 2, 1.5, 1, 0.5], [T.washer(), 0, 2, 1, 1], [T.dryer(), 1, 2, 1, 1], [T.dishwasher(), 2, 2, 1, 1],
      [T.security(), 0, 3, 1, 1], [T.garage(), 1, 3, 1, 1], [T.hotWater(), 2, 3, 1, 1], [T.solar(), 0, 4, 1, 0.5], [T.battery(), 1, 4, 1, 0.5]],
    ...subpages(3, 5),
  }) },
};
const FOR = { '1280x800': '1280x800', '1280x720': 'wide', '1024x600': 'wide', '800x480': '800x480', '720x720': 'square',
  '480x480': 'square', '480x800': '480x800' };
const CLASSIC = { '1280x800': [7, 5], '1280x720': [7, 4], '1024x600': [6, 4], '800x480': [5, 4], '720x720': [4, 4],
  '480x480': [4, 4], '480x800': [4, 6] };
const FOLDERS = [
  { id: 0, parent_id: 0, name: 'Home', icon_name: 'home' },
  { id: 1, parent_id: 0, name: 'Lights', icon_name: 'lightbulb-group' },
  { id: 2, parent_id: 0, name: 'Climate', icon_name: 'thermostat' },
  { id: 3, parent_id: 0, name: 'House', icon_name: 'home-city' },
  { id: 4, parent_id: 0, name: 'Scenes', icon_name: 'palette' },
  { id: 5, parent_id: 0, name: 'Garden', icon_name: 'flower' },
  { id: 6, parent_id: 3, name: 'Security', icon_name: 'shield-home' },
  { id: 7, parent_id: 3, name: 'Garage', icon_name: 'garage' },
  { id: 8, parent_id: 0, name: 'Energy', icon_name: 'lightning-bolt' },
];
const PAGES = [1, 2, 3, 8];

// The docs dashboard (doku.json, 720 x 720 only), for the docs' Tiles page
// (web/doku.js): Home holds one half-height folder tile per tile type, and
// each folder shows that type's tiles like the docs' pictures do, with the
// entities of the same demo home (web/house.js).
const DOCS_FOLDERS = [
  { id: 0, parent_id: 0, name: 'Home', icon_name: 'home' },
  ...[['Sensor', 'gauge'], ['Binary Sensor', 'door'], ['Number', 'numeric'], ['Select', 'form-dropdown'], ['Date/Time', 'clock-outline'],
    ['Energy', 'lightning-bolt'], ['Power Flow', 'transmission-tower'], ['Switch', 'lightbulb'], ['Cover', 'blinds'], ['Button', 'gesture-tap'],
    ['Weather', 'weather-partly-cloudy'], ['Media', 'speaker'], ['Climate', 'thermostat'], ['Fan', 'fan'], ['Lock', 'lock'],
    ['Alarm Panel', 'shield-home'], ['Camera', 'cctv'], ['Timer', 'timer-outline']]
    .map(([name, icon_name], i) => ({ id: i + 1, parent_id: 0, name, icon_name })),
];
function docsPages() {
  const types = {
    1: [[sensor('CO2', 'sensor.living_room_co2', 'ppm', 'molecule-co2', { icon_colors: tint('66BB6A') }), 0, 0, 1, 1],
      [T.washer(), 1, 0, 1, 1], [T.indoor(), 2, 0, 1, 0.5], [T.humidity(), 2, 0.5, 1, 0.5],
      [graph('Solar', 'sensor.pv_power', 'W', 'solar-power', 'FFA726'), 0, 1, 1.5, 1],
      [look('Outside', 'sensor.outdoor_temperature', '°C', 'thermometer', 5, 'FF7043'), 1.5, 1, 1.5, 1],
      [look('Battery', 'sensor.battery_level', '%', 'home-battery', 13, '66BB6A'), 0, 2, 1.5, 1]],
    2: [[T.door(), 0, 0, 1, 0.5]],
    3: [[T.hotWater(), 0, 0, 1, 1]],
    4: [[T.vacuum(), 0, 0, 1, 1]],
    5: [[tile(23, { title: 'Wake-up', sensor_entity: 'time.wake_up', icon_name: 'alarm' }), 0, 0, 1, 1]],
    6: [[energyBars('Solar yield', 'solar_total', 'solar-power', 'FFA726'), 0, 0, 1.5, 1],
      [energyBars('Consumption', 'consumption_total', 'home-lightning-bolt', '26A69A'), 1.5, 0, 1.5, 1]],
    7: [[powerFlow(), 0, 0, 2, 2]],
    // Switch layouts: sensor_decimals 1 dimmer bar, 2 switch bar, 3 icon button.
    8: [[light('Kitchen', 'light.kitchen', { sensor_decimals: 1 }), 0, 0, 1, 1], [light('Hallway', 'light.hallway', { sensor_decimals: 1 }), 1, 0, 1, 1],
      [light('Desk lamp', 'light.desk', { sensor_decimals: 2, icon_name: 'desk-lamp' }), 2, 0, 1, 1],
      [light('Coffee', 'switch.coffee_machine', { sensor_decimals: 2, icon_name: 'coffee-maker' }), 0, 1, 1, 1],
      [light('TV', 'switch.tv', { sensor_decimals: 3, icon_name: 'television' }), 1, 1, 1, 1]],
    9: [[T.blinds(), 0, 0, 1, 1]],
    10: SCENES.slice(0, 3).map(([t, i, e, c], n) => [scene(t, i, e, fill(c)), n, 0, 1, 1]),
    11: [[weather(), 0, 0, 2, 2]],
    12: [[media(), 0, 0, 2, 2]],
    13: [[thermostat('Living room', 'climate.living_room'), 0, 0, 1.5, 1], [thermostat('Bedroom', 'climate.bedroom'), 1.5, 0, 1.5, 1]],
    14: [[tile(26, { title: 'Ceiling fan', sensor_entity: 'fan.bedroom' }), 0, 0, 2, 1]],
    15: [[T.frontLock(), 0, 0, 1, 1], [lock('Back door', 'lock.back_door'), 1, 0, 1, 1]],
    16: [[T.alarmHome(), 0, 0, 2, 1]],
    17: [[camera('Garden', 'camera.garden', 'cctv'), 0, 0, 2, 2]],
    18: [[timer('Egg', 300), 0, 0, 1, 1], [timer('Pizza', 900), 1, 0, 1, 1]],
  };
  const home = DOCS_FOLDERS.slice(1).map((f, i) => [folder(f.name, f.icon_name, f.id), i % 3, Math.floor(i / 3) * 0.5, 1, 0.5]);
  return { 0: home, ...types };
}

// The upright layout of the landscape screens (grid_layout.h bar_grid, a half
// row counts half): the same tiles in the narrower grid, so the demo can turn
// its panel. Every folder needs a place there, or the panel refuses the switch
// (user 2026-10-12).
const UPRIGHT = { '1280x800': [4, 6.5], '1280x720': [3, 6], '1024x600': [3, 6], '800x480': [3, 5.5] };
const HEADING = 10, FOLDER = 4;

// One page's places in a cols x rows grid. Groups keep their shape: a heading
// with the tiles in the row right below it, and tiles of one width stacked in
// one column without a gap; a stack grows to whole cells where as many still
// fit side by side. The groups then take the first free place in reading
// order; a group that has none is placed tile by tile.
function uprightPage(list, cols, rows) {
  const eps = 1e-6;
  const items = list.map(([t, c, r, w, h]) => ({ t, c, r, w: Math.min(w, cols), h }));
  const used = new Set();
  const groups = [];
  for (const head of items.filter((i) => i.t.type === HEADING).sort((a, b) => a.r - b.r || a.c - b.c)) {
    const members = items.filter((i) => i.t.type !== HEADING && !used.has(i) && i.c >= head.c - eps &&
      i.c + i.w <= head.c + head.w + eps && i.r >= head.r + head.h - eps && i.r < head.r + head.h + 1 - eps);
    members.forEach((i) => used.add(i));
    used.add(head);
    groups.push(Object.assign([head, ...members], { heading: true }));
  }
  const rest = items.filter((i) => !used.has(i)).sort((a, b) => a.c - b.c || a.r - b.r);
  for (const item of rest) {
    const stack = groups.find((g) => g.stack && g.at(-1).c === item.c && g.at(-1).w === item.w &&
      Math.abs(item.r - (g.at(-1).r + g.at(-1).h)) < eps);
    if (stack) stack.push(item);
    else groups.push(Object.assign([item], { stack: true }));
  }
  for (const g of groups.filter((x) => x.stack)) {
    const w = g[0].w, whole = Math.ceil(w);
    if (whole !== w && whole <= cols && Math.floor(cols / whole) === Math.floor(cols / w)) g.forEach((i) => { i.w = whole; });
  }
  const box = (g) => {
    const c = Math.min(...g.map((i) => i.c)), r = Math.min(...g.map((i) => i.r));
    return { c, r, w: Math.max(...g.map((i) => i.c + i.w)) - c, h: Math.max(...g.map((i) => i.r + i.h)) - r };
  };
  const queue = groups.sort((a, b) => box(a).r - box(b).r || box(a).c - box(b).c);
  // Half cells: taken[y][x].
  const W = Math.round(cols * 2), H = Math.round(rows * 2);
  const taken = Array.from({ length: H }, () => new Array(W).fill(false));
  const free = (x, y, w, h) => {
    if (x + w > W || y + h > H) return false;
    for (let j = y; j < y + h; ++j) for (let i = x; i < x + w; ++i) if (taken[j][i]) return false;
    return true;
  };
  // A heading group one cell narrower: the heading, its tiles below it in
  // reading order, each at the first free place.
  const narrower = (g) => {
    const width = Math.ceil(box(g).w) - 1, members = g.slice(1).sort((a, b) => a.r - b.r || a.c - b.c);
    if (width < 1 || members.some((i) => i.w > width)) return null;
    const out = Object.assign([{ ...g[0], c: 0, r: 0, w: width }], { heading: true });
    const cells = [];
    const open = (x, y, w, h) => {
      for (let j = y; j < y + h; ++j) for (let i = x; i < x + w; ++i) if (cells[j]?.[i]) return false;
      return x + w <= width * 2;
    };
    for (const i of members) {
      const w = Math.round(i.w * 2), h = Math.round(i.h * 2);
      for (let y = 1; ; ++y) {
        const x = [...Array(width * 2 - w + 1).keys()].find((k) => (w % 2 || k % 2 === 0) && open(k, y, w, h));
        if (x === undefined) continue;
        for (let j = y; j < y + h; ++j) for (let k = x; k < x + w; ++k) (cells[j] ||= [])[k] = true;
        out.push({ ...i, c: x / 2, r: y / 2 });
        break;
      }
    }
    return out;
  };
  const places = {};
  while (queue.length) {
    const g = queue.shift(), b = box(g);
    const w = Math.round(b.w * 2), h = Math.round(b.h * 2), step = w % 2 ? 1 : 2;
    let spot = null;
    for (let y = 0; y + h <= H && !spot; ++y) for (let x = 0; x + w <= W; x += step) if (free(x, y, w, h)) { spot = [x, y]; break; }
    if (!spot) {
      const slim = g.heading ? narrower(g) : null;
      if (slim) { queue.unshift(slim); continue; }
      if (g.length > 1) { queue.unshift(...g.map((i) => [i])); continue; }
      if (g[0].t.type === FOLDER) throw new Error(`upright ${cols} x ${rows}: no place for the folder "${g[0].t.title}"`);
      console.warn(`[demo] upright ${cols} x ${rows}: "${g[0].t.title || g[0].t.scene_alias}" left out`);
      continue;
    }
    for (const i of g) {
      const x = spot[0] + Math.round((i.c - b.c) * 2), y = spot[1] + Math.round((i.r - b.r) * 2);
      const iw = Math.round(i.w * 2), ih = Math.round(i.h * 2);
      for (let j = y; j < y + ih; ++j) for (let k = x; k < x + iw; ++k) taken[j][k] = true;
      places[String(i.t.view_id)] = [x / 2, y / 2, iw / 2, ih / 2];
    }
  }
  return places;
}

// docs: the docs dashboard instead of the demo's (720 x 720 only).
function exportFor(size, docs = false) {
  nextId = 1;
  const [width, height] = size.split('x').map(Number);
  const pages = docs ? docsPages() : SIZES[FOR[size]].pages();
  const folders = docs ? DOCS_FOLDERS : FOLDERS, headPages = docs ? [] : PAGES;
  const [classicCols, classicRows] = CLASSIC[size];
  const grids = {}, places = {}, upright = {};
  for (const [id, list] of Object.entries(pages)) {
    grids[id] = list.map(([t, col, row, w, h]) => ({ ...t, col, row, span_w: w, span_h: h }));
    places[id] = Object.fromEntries(list.map(([t, col, row, w, h]) => [String(t.view_id), [col, row, w, h]]));
    if (UPRIGHT[size]) upright[id] = uprightPage(list, ...UPRIGHT[size]);
  }
  // The head bar pages' folder tiles exist only in the classic grid (the
  // head bar's dots open those pages), in its last column.
  const layout = SIZES[FOR[size]];
  if (!layout.noPages) headPages.forEach((page, i) => {
    const f = folders.find((x) => x.id === page);
    grids[0].push({ ...folder(f.name, f.icon_name, page), col: classicCols - 1, row: i, span_w: 1, span_h: 1, layout_hidden: true });
  });
  return {
    version: 3,
    exported_at: new Date().toISOString(),
    folders,
    grids,
    // Hidden; parked in the classic grid's last row, which the head bar
    // layout's places leave free (the last column holds the page folders).
    // Without pages (480 x 800) the upright places take every row but leave
    // the last column free: the import refused the Lights folder at (0, 5).
    settings_tile: { hidden: true, title: 'Settings', icon_name: 'cog', bg_color: 0,
      col: layout.noPages ? classicCols - 1 : 0, row: classicRows - 1, span_w: 1, span_h: 1 },
    // A screen taller than wide shows the upright layout (grid_layout.h
    // Layout::kPortrait); its head bar layout would be the turned one.
    layouts: { screen_width: width, screen_height: height, active: height > width ? 'portrait' : 'bar',
      places: { [height > width ? 'portrait' : 'bar']: places, ...(UPRIGHT[size] ? { portrait: upright } : {}),
        classic_parked: {}, pages: layout.noPages ? [] : headPages } },
  };
}

for (const size of Object.keys(FOR)) {
  const folderPath = path.join(BUILDS, 'web-' + size);
  if (!fs.existsSync(folderPath)) continue;
  const file = path.join(folderPath, 'demo.json');
  fs.writeFileSync(file, JSON.stringify(exportFor(size), null, 1));
  console.log('[demo] ' + file);
}
const docsFolder = path.join(BUILDS, 'web-720x720');
if (fs.existsSync(docsFolder)) {
  const file = path.join(docsFolder, 'doku.json');
  fs.writeFileSync(file, JSON.stringify(exportFor('720x720', true), null, 1));
  console.log('[docs] ' + file);
}
