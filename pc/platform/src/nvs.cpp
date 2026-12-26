// The settings store on files. A value is one file <data>/nvs/<namespace>/<key>:
// one type byte, then the value. Writes go to a temporary file that is synced
// and renamed, so a power cut leaves the old or the new value, never half of one.
#include "nvs_flash.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "ht_linux.h"

namespace {

struct Handle { std::string dir; bool writable; };
std::recursive_mutex g_mutex;
std::map<nvs_handle_t, Handle> g_handles;
nvs_handle_t g_next = 1;

using Lock = std::lock_guard<std::recursive_mutex>;

std::string root() { return ht_linux_data_dir() + "/nvs"; }

// Keys and namespaces are the firmware's own names; anything that could leave
// the folder is refused.
bool valid_name(const char* name) {
  if (!name || !*name || strlen(name) >= NVS_KEY_NAME_MAX_SIZE) return false;
  return name[0] != '.' && !strchr(name, '/');
}

bool read_file(const std::string& path, std::vector<uint8_t>* out) {
  const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
  if (fd < 0) return false;
  struct stat st{};
  bool ok = fstat(fd, &st) == 0;
  if (ok) {
    out->resize(static_cast<size_t>(st.st_size));
    size_t at = 0;
    while (at < out->size()) {
      const ssize_t n = read(fd, out->data() + at, out->size() - at);
      if (n <= 0) { ok = false; break; }
      at += static_cast<size_t>(n);
    }
  }
  close(fd);
  return ok && !out->empty();
}

esp_err_t find(nvs_handle_t h, const char* key, Handle** handle, std::string* path) {
  const auto it = g_handles.find(h);
  if (it == g_handles.end()) return ESP_ERR_NVS_INVALID_HANDLE;
  if (!valid_name(key)) return ESP_ERR_NVS_INVALID_NAME;
  *handle = &it->second;
  *path = it->second.dir + "/" + key;
  return ESP_OK;
}

esp_err_t store(nvs_handle_t h, const char* key, uint8_t type, const void* data, size_t length) {
  Lock lock(g_mutex);
  Handle* handle;
  std::string path;
  if (const esp_err_t err = find(h, key, &handle, &path)) return err;
  if (!handle->writable) return ESP_ERR_NVS_READ_ONLY;
  std::vector<uint8_t> next(1 + length);
  next[0] = type;
  if (length) memcpy(next.data() + 1, data, length);
  std::vector<uint8_t> old;
  if (read_file(path, &old) && old == next) return ESP_OK;
  const std::string temp = handle->dir + "/." + key + ".new";
  const int fd = open(temp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
  if (fd < 0) return ESP_ERR_NVS_NOT_ENOUGH_SPACE;
  size_t at = 0;
  while (at < next.size()) {
    const ssize_t n = write(fd, next.data() + at, next.size() - at);
    if (n <= 0) break;
    at += static_cast<size_t>(n);
  }
  const bool ok = at == next.size() && fsync(fd) == 0;
  close(fd);
  if (!ok || rename(temp.c_str(), path.c_str()) != 0) { unlink(temp.c_str()); return ESP_ERR_NVS_NOT_ENOUGH_SPACE; }
  const int dir = open(handle->dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if (dir >= 0) { fsync(dir); close(dir); }
  return ESP_OK;
}

esp_err_t load(nvs_handle_t h, const char* key, uint8_t type, std::vector<uint8_t>* out) {
  Lock lock(g_mutex);
  Handle* handle;
  std::string path;
  if (const esp_err_t err = find(h, key, &handle, &path)) return err;
  if (!read_file(path, out)) return ESP_ERR_NVS_NOT_FOUND;
  // Like ESP-IDF: a key stored with another type does not exist for this call.
  return (*out)[0] == type ? ESP_OK : ESP_ERR_NVS_NOT_FOUND;
}

template <typename T>
esp_err_t load_int(nvs_handle_t h, const char* key, uint8_t type, T* out) {
  std::vector<uint8_t> raw;
  if (const esp_err_t err = load(h, key, type, &raw)) return err;
  if (raw.size() != 1 + sizeof(T)) return ESP_ERR_NVS_INVALID_LENGTH;
  memcpy(out, raw.data() + 1, sizeof(T));
  return ESP_OK;
}

esp_err_t load_bytes(nvs_handle_t h, const char* key, uint8_t type, void* out, size_t* length) {
  std::vector<uint8_t> raw;
  if (const esp_err_t err = load(h, key, type, &raw)) return err;
  const size_t size = raw.size() - 1;
  if (!out) { *length = size; return ESP_OK; }
  if (*length < size) { *length = size; return ESP_ERR_NVS_INVALID_LENGTH; }
  if (size) memcpy(out, raw.data() + 1, size);
  *length = size;
  return ESP_OK;
}

template <typename Visit>
void each_key(const std::string& dir, Visit visit) {
  DIR* d = opendir(dir.c_str());
  if (!d) return;
  while (const dirent* e = readdir(d)) if (e->d_name[0] != '.') visit(std::string(e->d_name));
  closedir(d);
}

size_t count_keys(const std::string& dir) {
  size_t n = 0;
  each_key(dir, [&](const std::string&) { n++; });
  return n;
}

}  // namespace

extern "C" {

esp_err_t nvs_flash_init(void) {
  mkdir(ht_linux_data_dir().c_str(), 0700);
  return mkdir(root().c_str(), 0700) == 0 || errno == EEXIST ? ESP_OK : ESP_FAIL;
}
esp_err_t nvs_flash_init_partition(const char*) { return nvs_flash_init(); }
esp_err_t nvs_flash_deinit(void) { return ESP_OK; }

esp_err_t nvs_flash_erase(void) {
  Lock lock(g_mutex);
  each_key(root(), [](const std::string& ns) {
    const std::string dir = root() + "/" + ns;
    each_key(dir, [&](const std::string& key) { unlink((dir + "/" + key).c_str()); });
    rmdir(dir.c_str());
  });
  return ESP_OK;
}

esp_err_t nvs_open(const char* ns, nvs_open_mode_t mode, nvs_handle_t* out) {
  Lock lock(g_mutex);
  if (!valid_name(ns)) return ESP_ERR_NVS_INVALID_NAME;
  nvs_flash_init();
  const std::string dir = root() + "/" + ns;
  if (mode == NVS_READWRITE) mkdir(dir.c_str(), 0700);
  struct stat st{};
  if (stat(dir.c_str(), &st) != 0) return ESP_ERR_NVS_NOT_FOUND;
  *out = g_next++;
  g_handles[*out] = {dir, mode == NVS_READWRITE};
  return ESP_OK;
}
esp_err_t nvs_open_from_partition(const char*, const char* ns, nvs_open_mode_t mode, nvs_handle_t* out) { return nvs_open(ns, mode, out); }
void nvs_close(nvs_handle_t h) { Lock lock(g_mutex); g_handles.erase(h); }
esp_err_t nvs_commit(nvs_handle_t) { return ESP_OK; }

esp_err_t nvs_erase_key(nvs_handle_t h, const char* key) {
  Lock lock(g_mutex);
  Handle* handle;
  std::string path;
  if (const esp_err_t err = find(h, key, &handle, &path)) return err;
  if (!handle->writable) return ESP_ERR_NVS_READ_ONLY;
  return unlink(path.c_str()) == 0 ? ESP_OK : ESP_ERR_NVS_NOT_FOUND;
}

esp_err_t nvs_erase_all(nvs_handle_t h) {
  Lock lock(g_mutex);
  const auto it = g_handles.find(h);
  if (it == g_handles.end()) return ESP_ERR_NVS_INVALID_HANDLE;
  if (!it->second.writable) return ESP_ERR_NVS_READ_ONLY;
  each_key(it->second.dir, [&](const std::string& key) { unlink((it->second.dir + "/" + key).c_str()); });
  return ESP_OK;
}

esp_err_t nvs_find_key(nvs_handle_t h, const char* key, nvs_type_t* type) {
  Lock lock(g_mutex);
  Handle* handle;
  std::string path;
  if (const esp_err_t err = find(h, key, &handle, &path)) return err;
  std::vector<uint8_t> raw;
  if (!read_file(path, &raw)) return ESP_ERR_NVS_NOT_FOUND;
  if (type) *type = static_cast<nvs_type_t>(raw[0]);
  return ESP_OK;
}

esp_err_t nvs_get_stats(const char*, nvs_stats_t* stats) {
  Lock lock(g_mutex);
  *stats = {};
  each_key(root(), [&](const std::string& ns) { stats->namespace_count++; stats->used_entries += count_keys(root() + "/" + ns); });
  stats->total_entries = 16384;
  stats->free_entries = stats->available_entries = stats->total_entries - stats->used_entries;
  return ESP_OK;
}

esp_err_t nvs_get_used_entry_count(nvs_handle_t h, size_t* used) {
  Lock lock(g_mutex);
  const auto it = g_handles.find(h);
  if (it == g_handles.end()) return ESP_ERR_NVS_INVALID_HANDLE;
  *used = count_keys(it->second.dir);
  return ESP_OK;
}

#define HT_NVS_INT(name, type, tag) \
  esp_err_t nvs_set_##name(nvs_handle_t h, const char* key, type value) { return store(h, key, tag, &value, sizeof(value)); } \
  esp_err_t nvs_get_##name(nvs_handle_t h, const char* key, type* out) { return load_int(h, key, tag, out); }
HT_NVS_INT(u8, uint8_t, NVS_TYPE_U8) HT_NVS_INT(i8, int8_t, NVS_TYPE_I8)
HT_NVS_INT(u16, uint16_t, NVS_TYPE_U16) HT_NVS_INT(i16, int16_t, NVS_TYPE_I16)
HT_NVS_INT(u32, uint32_t, NVS_TYPE_U32) HT_NVS_INT(i32, int32_t, NVS_TYPE_I32)
HT_NVS_INT(u64, uint64_t, NVS_TYPE_U64) HT_NVS_INT(i64, int64_t, NVS_TYPE_I64)

esp_err_t nvs_set_str(nvs_handle_t h, const char* key, const char* value) { return store(h, key, NVS_TYPE_STR, value, strlen(value) + 1); }
esp_err_t nvs_get_str(nvs_handle_t h, const char* key, char* out, size_t* length) { return load_bytes(h, key, NVS_TYPE_STR, out, length); }
esp_err_t nvs_set_blob(nvs_handle_t h, const char* key, const void* value, size_t length) { return store(h, key, NVS_TYPE_BLOB, value, length); }
esp_err_t nvs_get_blob(nvs_handle_t h, const char* key, void* out, size_t* length) { return load_bytes(h, key, NVS_TYPE_BLOB, out, length); }

}  // extern "C"
