// Host-side file access for the map core: stdio files and a directory that
// stands in for the device's LittleFS root.
#pragma once

#include <dirent.h>
#include <stdio.h>
#include <string.h>

#include <string>

#include "app.h"
#include "tpk.h"

class StdioFile : public ts::RandomAccessFile {
 public:
  static StdioFile *open(const std::string &path) {
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) return nullptr;
    return new StdioFile(f);
  }
  ~StdioFile() override { fclose(f_); }
  uint32_t size() const override { return size_; }
  bool readAt(uint32_t off, void *dst, uint32_t n) override {
    if ((uint64_t)off + n > size_) return false;
    if (fseek(f_, (long)off, SEEK_SET) != 0) return false;
    return fread(dst, 1, n, f_) == n;
  }

 private:
  explicit StdioFile(FILE *f) : f_(f) {
    fseek(f_, 0, SEEK_END);
    size_ = (uint32_t)ftell(f_);
  }
  FILE *f_;
  uint32_t size_ = 0;
};

// Maps "/maps/x.tpk" to "<root>/maps/x.tpk".
class DirHost : public ts::AppHost {
 public:
  explicit DirHost(std::string root) : root_(std::move(root)) {}
  int listFiles(const char *dir, const char *ext, char names[][ts::kNameLen], int max) override {
    DIR *d = opendir((root_ + dir).c_str());
    if (!d) return 0;
    int n = 0;
    size_t el = strlen(ext);
    while (dirent *e = readdir(d)) {
      size_t l = strlen(e->d_name);
      if (l <= el || l >= (size_t)ts::kNameLen || strcmp(e->d_name + l - el, ext) != 0) continue;
      if (n < max) snprintf(names[n++], ts::kNameLen, "%s", e->d_name);
    }
    closedir(d);
    return n;
  }
  ts::RandomAccessFile *openFile(const char *path) override { return StdioFile::open(root_ + path); }

 private:
  std::string root_;
};
