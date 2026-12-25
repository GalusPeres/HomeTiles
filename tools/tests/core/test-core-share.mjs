// The camera's 2 s lines name who had its core (src/core/tasks/core_share.cpp):
// b61 to b63 guessed it from the pictures' rate, and the network worker, a
// sixth of the core, stayed unseen until a core dump. FreeRTOS' counter of a
// task wraps after 71 minutes, tasks another chip has not are left out.
import assert from 'node:assert/strict';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {readRepoFile} from '../../lib/admin-source.mjs';

const files = {
  'esp_timer.h': '#pragma once\n#include <cstdint>\nint64_t esp_timer_get_time();\n',
  'freertos/FreeRTOS.h': '#pragma once\n#include <cstdint>\nconstexpr int pdFALSE = 0;\nenum eTaskState { eRunning };\n',
  'freertos/task.h': `#pragma once
struct Shim { const char* name; uint32_t used; };
using TaskHandle_t = Shim*;
struct TaskStatus_t { uint32_t ulRunTimeCounter = 0; };
void vTaskGetInfo(TaskHandle_t task, TaskStatus_t* status, int free_stack, eTaskState state);
TaskHandle_t xTaskGetHandle(const char* name);
`,
};
const harness = String.raw`
#include <cstdio>
#include <cstring>
#include "src/core/tasks/core_share.h"
int64_t g_now = 4294900000LL;   // the time wraps too
Shim g_tasks[] = {{"cameraDecode", 4294960000u}, {"wifi", 100}, {"IDLE0", 5}};
int64_t esp_timer_get_time() { return g_now; }
void vTaskGetInfo(TaskHandle_t task, TaskStatus_t* status, int free_stack, eTaskState state) {
  if (free_stack != pdFALSE || state != eRunning) std::puts("asks for more than the counter");
  status->ulRunTimeCounter = task->used;
}
TaskHandle_t xTaskGetHandle(const char* name) {
  for (auto& task : g_tasks) if (!std::strcmp(task.name, name)) return &task;
  return nullptr;
}
int main() {
  CoreShare share;
  share.add("decode", &g_tasks[0]);
  share.addByName("sdio", "sdio_read");
  share.addByName("wifi", "wifi");
  share.add("idle", &g_tasks[2]);
  share.add("none", nullptr);
  char line[64], shorter[12];
  g_now += 2000000; g_tasks[0].used += 940000; g_tasks[1].used += 205000; g_tasks[2].used += 610000;
  share.take(line, sizeof(line)); std::puts(line);
  g_now += 1000000; g_tasks[0].used += 1000000;
  share.take(line, sizeof(line)); std::puts(line);
  g_now += 1000000; g_tasks[0].used += 500000;
  share.take(shorter, sizeof(shorter)); std::puts(shorter);
  share.take(line, sizeof(line)); std::puts(line);
}
`;
const ran = compileAndRun({label: 'Who has the core', harness, files, sources: ['src/core/tasks/core_share.cpp']});
if (ran !== null) assert.equal(ran, 'decode 47% wifi 10% idle 31%\ndecode 100% wifi 0% idle 0%\ndecode 50% \n\n');
// Every task it looks at outlives it: the decoder's ends after the loop.
const stream = readRepoFile('src/video/camera_stream.cpp').replace(/\r\n/g, '\n');
const loop = stream.lastIndexOf('core_share.take(share, sizeof(share));');
assert.ok(loop > 0 && loop < stream.lastIndexOf('g_picture_beside.finish()'));
console.log('Who has the core while a camera streams: PASS');
