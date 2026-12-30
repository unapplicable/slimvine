/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SLIMVINE_TEST_ENV_H
#define SLIMVINE_TEST_ENV_H

#include <ftw.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <string>

namespace slimvine_test {

inline int remove_entry(const char *path, const struct stat *, int, struct FTW *) {
    return remove(path);
}

inline void remove_tree(const std::string &path) {
    if (!path.empty()) {
        nftw(path.c_str(), remove_entry, 64, FTW_DEPTH | FTW_PHYS);
    }
}

class TempDir {
public:
    TempDir() {
        char pattern[] = "/tmp/slimvine-test-XXXXXX";
        char *made = mkdtemp(pattern);
        if (made) path_ = made;
    }
    ~TempDir() { remove_tree(path_); }
    const std::string &path() const { return path_; }
    const char *c_str() const { return path_.c_str(); }

private:
    TempDir(const TempDir &);
    TempDir &operator=(const TempDir &);
    std::string path_;
};

class EnvVar {
public:
    EnvVar(const char *name, const char *value) : name_(name) {
        const char *old = getenv(name);
        had_old_ = old != nullptr;
        if (old) old_ = old;
        set_value(value);
    }
    ~EnvVar() {
        if (had_old_) setenv(name_.c_str(), old_.c_str(), 1);
        else unsetenv(name_.c_str());
    }
    void set_value(const char *value) {
        if (value) setenv(name_.c_str(), value, 1);
        else unsetenv(name_.c_str());
    }

private:
    EnvVar(const EnvVar &);
    EnvVar &operator=(const EnvVar &);
    std::string name_;
    std::string old_;
    bool had_old_ = false;
};

} // namespace slimvine_test

#endif
