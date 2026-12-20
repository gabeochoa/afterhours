#pragma once

// Paths, and the little of a filesystem the library asks for.
//
// afterhours::fs is std::filesystem ordinarily, so a game that hands a
// files::get_save_path() to a std::filesystem::path keeps doing it. In the
// lite runtime profile it is the subset below, over POSIX and the wide
// Windows CRT and Win32 calls, which is why the call sites spell fs:: in
// both profiles and only the type underneath changes. That change is the
// profile's main interface break and it is meant to be visible: a lite
// path is not a std::filesystem::path, and converting is path.string().
//
// Unicode is the reason this is a type and not a std::string. On Windows
// the storage is UTF-16 and c_str() is what _wopen takes, so a path that
// came from the operating system or a wide string survives exactly,
// unpaired surrogates included. Narrow strings are UTF-8 in afterhours,
// so they are decoded as UTF-8 here rather than through the ANSI code
// page std::filesystem would use, which is also what sago's Windows
// folders already return. On POSIX the bytes are kept as they are. A
// string() of something that was never valid UTF-8 or UTF-16 has
// replacement characters in it; the path itself does not.
//
// What is here is what ECS, UI, graphics, and files use: joining, parts,
// filename and parent, lexical normalisation, absolute and canonical,
// status, directories, remove, iteration, and a modification stamp.
// Permissions, copies, hard links, space, relative paths, and the rest of
// std::filesystem are not, and a lite game that needs them calls the
// operating system. Errors report through std::error_code with the
// meanings the callers already rely on: a missing path exists() is false
// with no error, is_regular_file() is false with one, and a successful
// call clears it. A directory's entries are read when it is opened, so
// deleting a temp file while sweeping its directory cannot confuse the
// walk; std::filesystem leaves that unspecified.

#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#ifndef AFTER_HOURS_LITE_RUNTIME

#include <filesystem>

namespace afterhours {
namespace fs = std::filesystem;
} // namespace afterhours

#else

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <utility>

#ifdef _WIN32
#include <direct.h>
#include <io.h>
#include <sys/stat.h>
#include <wchar.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#ifdef _WIN32
// Declared with the types windows.h declares them with, as files.h already
// does for MoveFileExW, rather than included: that header collides with
// raylib in the same unit, and a game may include either first. The layouts
// behind the forward declarations are read through our own structs below.
struct _SECURITY_ATTRIBUTES;
struct _BY_HANDLE_FILE_INFORMATION;
struct _FILETIME;
extern "C" __declspec(dllimport) unsigned long __stdcall GetLastError();
extern "C" __declspec(dllimport) unsigned long __stdcall GetFileAttributesW(
    const wchar_t *);
extern "C" __declspec(dllimport) unsigned long __stdcall GetTempPathW(
    unsigned long, wchar_t *);
extern "C" __declspec(dllimport) void *__stdcall CreateFileW(
    const wchar_t *, unsigned long, unsigned long, _SECURITY_ATTRIBUTES *,
    unsigned long, unsigned long, void *);
extern "C" __declspec(dllimport) int __stdcall CloseHandle(void *);
extern "C" __declspec(dllimport) unsigned long
    __stdcall GetFinalPathNameByHandleW(void *, wchar_t *, unsigned long,
                                        unsigned long);
extern "C" __declspec(dllimport) int __stdcall GetFileInformationByHandle(
    void *, _BY_HANDLE_FILE_INFORMATION *);
extern "C" __declspec(dllimport) int __stdcall GetFileTime(void *, _FILETIME *,
                                                            _FILETIME *,
                                                            _FILETIME *);
#endif

namespace afterhours {
namespace fs {

namespace detail {

// UTF-8 and UTF-16, written here rather than borrowed from windows.h so a
// unit that only names a path does not parse the Windows headers, and so
// the conversion can be tested on a machine with no Windows on it. A byte
// or surrogate that names no codepoint becomes U+FFFD.
inline void append_utf8(std::string &out, std::uint32_t cp) {
  if (cp < 0x80) {
    out += static_cast<char>(cp);
  } else if (cp < 0x800) {
    out += static_cast<char>(0xC0 | (cp >> 6));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  } else if (cp < 0x10000) {
    out += static_cast<char>(0xE0 | (cp >> 12));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  } else {
    out += static_cast<char>(0xF0 | (cp >> 18));
    out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  }
}

inline std::uint32_t take_utf8(std::string_view text, std::size_t &at) {
  const auto byte = [&](std::size_t i) {
    return static_cast<unsigned char>(text[i]);
  };
  const unsigned char first = byte(at);
  const std::size_t length = first < 0x80   ? 1
                             : first < 0xC2 ? 0
                             : first < 0xE0 ? 2
                             : first < 0xF0 ? 3
                             : first < 0xF5 ? 4
                                            : 0;
  if (!length || at + length > text.size()) {
    at++;
    return 0xFFFD;
  }
  std::uint32_t cp = first & (length == 1 ? 0x7F : 0x7F >> length);
  for (std::size_t i = 1; i < length; i++) {
    if ((byte(at + i) & 0xC0) != 0x80) {
      at++;
      return 0xFFFD;
    }
    cp = cp << 6 | (byte(at + i) & 0x3F);
  }
  const std::uint32_t least = length == 2 ? 0x80 : length == 3 ? 0x800 : 0x10000;
  at += length;
  if ((length > 1 && cp < least) || cp > 0x10FFFF ||
      (cp >= 0xD800 && cp <= 0xDFFF))
    return 0xFFFD;
  return cp;
}

inline std::u16string utf8_to_utf16(std::string_view text) {
  std::u16string out;
  for (std::size_t at = 0; at < text.size();) {
    const std::uint32_t cp = take_utf8(text, at);
    if (cp < 0x10000) {
      out += static_cast<char16_t>(cp);
    } else {
      out += static_cast<char16_t>(0xD800 + ((cp - 0x10000) >> 10));
      out += static_cast<char16_t>(0xDC00 + ((cp - 0x10000) & 0x3FF));
    }
  }
  return out;
}

inline std::string utf16_to_utf8(std::u16string_view text) {
  std::string out;
  for (std::size_t at = 0; at < text.size(); at++) {
    std::uint32_t cp = text[at];
    if (cp >= 0xD800 && cp <= 0xDBFF && at + 1 < text.size() &&
        text[at + 1] >= 0xDC00 && text[at + 1] <= 0xDFFF) {
      cp = 0x10000 + ((cp - 0xD800) << 10) + (text[++at] - 0xDC00);
    } else if (cp >= 0xD800 && cp <= 0xDFFF) {
      cp = 0xFFFD;
    }
    append_utf8(out, cp);
  }
  return out;
}

} // namespace detail

class path {
public:
#ifdef _WIN32
  using value_type = wchar_t;
#else
  using value_type = char;
#endif
  using string_type = std::basic_string<value_type>;

  static constexpr value_type preferred_separator =
#ifdef _WIN32
      L'\\';
#else
      '/';
#endif

  path() = default;

  path(const char *text) : path(text ? std::string_view(text) : "") {}

  path(std::string_view text) { *this = from_utf8(text); }

  path(const std::string &text) : path(std::string_view(text)) {}

  path(const std::u8string &text)
      : path(std::string_view(reinterpret_cast<const char *>(text.data()),
                              text.size())) {}

#ifdef _WIN32
  path(const wchar_t *text) : text_(text ? text : L"") {}

  path(std::wstring text) : text_(std::move(text)) {}

  path(std::wstring_view text) : text_(text) {}
#endif

  [[nodiscard]] bool empty() const { return text_.empty(); }

  void clear() { text_.clear(); }

  [[nodiscard]] const value_type *c_str() const { return text_.c_str(); }

  [[nodiscard]] const string_type &native() const { return text_; }

  [[nodiscard]] std::string string() const {
#ifdef _WIN32
    return detail::utf16_to_utf8(
        std::u16string(text_.begin(), text_.end()));
#else
    return text_;
#endif
  }

  [[nodiscard]] std::u8string u8string() const {
    const std::string text = string();
    return {reinterpret_cast<const char8_t *>(text.data()),
            reinterpret_cast<const char8_t *>(text.data()) + text.size()};
  }

  [[nodiscard]] std::string generic_string() const {
    std::string text = string();
    for (char &c : text)
      if (c == '\\')
        c = '/';
    return text;
  }

  [[nodiscard]] path root_name() const {
    return of(text_.substr(0, roots().name));
  }

  [[nodiscard]] path root_directory() const {
    const Roots root = roots();
    return of(text_.substr(root.name, root.directory - root.name));
  }

  [[nodiscard]] path relative_path() const {
    return of(text_.substr(roots().directory));
  }

  [[nodiscard]] bool has_root_name() const { return roots().name > 0; }

  [[nodiscard]] bool has_root_directory() const {
    const Roots root = roots();
    return root.directory > root.name;
  }

  [[nodiscard]] bool is_absolute() const {
#ifdef _WIN32
    // A drive and a directory, or a share. \foo and C:foo are both
    // relative to something the process decides.
    return has_root_name() && has_root_directory();
#else
    return has_root_directory();
#endif
  }

  [[nodiscard]] bool is_relative() const { return !is_absolute(); }

  [[nodiscard]] path filename() const {
    if (text_.empty() || is_separator(text_.back()))
      return {};
    const std::size_t root = roots().directory;
    if (root >= text_.size())
      return {};
    const std::size_t sep = text_.find_last_of(separators());
    if (sep == string_type::npos || sep < root)
      return of(text_.substr(root));
    return of(text_.substr(sep + 1));
  }

  [[nodiscard]] bool has_filename() const { return !filename().empty(); }

  [[nodiscard]] path parent_path() const {
    const std::size_t root = roots().directory;
    if (text_.size() <= root)
      return *this;
    std::size_t end = text_.size();
    if (is_separator(text_.back())) {
      while (end > root && is_separator(text_[end - 1]))
        end--;
      return of(text_.substr(0, end));
    }
    const std::size_t sep = text_.find_last_of(separators(), end - 1);
    if (sep == string_type::npos)
      return root_name();
    if (sep < root)
      return of(text_.substr(0, root));
    end = sep;
    while (end > root && is_separator(text_[end - 1]))
      end--;
    return of(text_.substr(0, end == root ? root : end));
  }

  [[nodiscard]] bool has_parent_path() const {
    return !parent_path().empty();
  }

  [[nodiscard]] path extension() const {
    const string_type name = filename().text_;
    if (name == dots(1) || name == dots(2))
      return {};
    const std::size_t dot = name.rfind(value_type('.'));
    if (dot == string_type::npos || dot == 0)
      return {};
    return of(name.substr(dot));
  }

  [[nodiscard]] bool has_extension() const { return !extension().empty(); }

  [[nodiscard]] path stem() const {
    const string_type name = filename().text_;
    const std::size_t ext = extension().text_.size();
    return of(name.substr(0, name.size() - ext));
  }

  // The parts std::filesystem iterates: a root name, a root directory, the
  // names between separators, and an empty part for a trailing separator,
  // which is what makes a/ and a different paths.
  [[nodiscard]] std::vector<path> parts() const {
    std::vector<path> out;
    if (text_.empty())
      return out;
    const Roots root = roots();
    if (root.name)
      out.push_back(of(text_.substr(0, root.name)));
    if (root.directory > root.name)
      out.push_back(of(string_type(1, preferred_separator)));
    std::size_t at = root.directory;
    while (at < text_.size()) {
      const std::size_t sep = text_.find_first_of(separators(), at);
      if (sep == string_type::npos) {
        out.push_back(of(text_.substr(at)));
        break;
      }
      if (sep > at)
        out.push_back(of(text_.substr(at, sep - at)));
      at = sep + 1;
      if (at == text_.size())
        out.emplace_back();
    }
    return out;
  }

  struct iterator {
    std::vector<path> all;
    std::size_t at = 0;

    path operator*() const { return all[at]; }
    iterator &operator++() {
      at++;
      return *this;
    }
    iterator operator++(int) {
      iterator before = *this;
      at++;
      return before;
    }
    bool operator==(const iterator &other) const { return at == other.at; }
    bool operator!=(const iterator &other) const { return at != other.at; }
  };

  [[nodiscard]] iterator begin() const { return {parts(), 0}; }

  [[nodiscard]] iterator end() const {
    std::vector<path> all = parts();
    const std::size_t size = all.size();
    return {std::move(all), size};
  }

  [[nodiscard]] path lexically_normal() const {
    if (text_.empty())
      return {};
    const Roots root = roots();
    string_type prefix = text_.substr(0, root.name);
    if (root.directory > root.name)
      prefix += preferred_separator;
    std::vector<string_type> kept;
    bool trailing = false;
    for (const path &part : parts()) {
      const string_type &name = part.text_;
      if (name.empty() || name == dots(1)) {
        trailing = true;
        continue;
      }
      if (kept.empty() && out_of_relative(name, root))
        continue; // the root itself
      trailing = false;
      if (name == dots(2)) {
        trailing = true;
        if (!kept.empty() && kept.back() != dots(2))
          kept.pop_back();
        else if (!is_absolute())
          kept.push_back(name);
        continue;
      }
      kept.push_back(name);
    }
    if (kept.empty())
      return prefix.empty() ? of(dots(1)) : of(prefix);
    string_type out = prefix;
    for (std::size_t i = 0; i < kept.size(); i++) {
      if (i)
        out += preferred_separator;
      out += kept[i];
    }
    if (trailing && kept.back() != dots(2))
      out += preferred_separator;
    return of(out);
  }

  path &operator/=(const path &other) {
    if (other.is_absolute() ||
        (other.has_root_name() && other.root_name() != root_name())) {
      *this = other;
      return *this;
    }
    if (other.has_root_directory()) {
      *this = of(root_name().text_ + other.text_);
      return *this;
    }
    if (text_.empty()) {
      *this = other;
      return *this;
    }
    // Not after a separator, and not after a bare root name: C: and a name
    // is C:name, which is relative to that drive's own directory.
    if (!is_separator(text_.back()) && text_.size() > roots().name)
      text_ += preferred_separator;
    text_ += other.text_;
    return *this;
  }

  path &operator+=(const path &other) {
    text_ += other.text_;
    return *this;
  }

  path &operator+=(std::string_view other) {
    return *this += path(other);
  }

  path &operator+=(const std::string &other) {
    return *this += path(other);
  }

  path &operator+=(const char *other) { return *this += path(other); }

  friend path operator/(path left, const path &right) {
    return left /= right;
  }

  // By parts, as std::filesystem compares, so a//b is a/b and a/ is not a.
  friend int compare(const path &a, const path &b) {
    const std::vector<path> left = a.parts();
    const std::vector<path> right = b.parts();
    for (std::size_t i = 0; i < left.size() && i < right.size(); i++)
      if (const int order = left[i].text_.compare(right[i].text_))
        return order;
    return left.size() < right.size() ? -1 : left.size() > right.size();
  }

  friend bool operator==(const path &a, const path &b) {
    return compare(a, b) == 0;
  }

  friend bool operator!=(const path &a, const path &b) { return !(a == b); }

  friend bool operator<(const path &a, const path &b) {
    return compare(a, b) < 0;
  }

  friend bool operator<=(const path &a, const path &b) {
    return compare(a, b) <= 0;
  }

  friend bool operator>(const path &a, const path &b) { return b < a; }

  friend bool operator>=(const path &a, const path &b) { return b <= a; }

private:
  struct Roots {
    std::size_t name = 0;      // where the root name ends
    std::size_t directory = 0; // where the root directory ends
  };

  string_type text_;

  static bool is_separator(value_type c) {
#ifdef _WIN32
    return c == L'/' || c == L'\\';
#else
    return c == '/';
#endif
  }

  static string_type separators() {
#ifdef _WIN32
    return L"/\\";
#else
    return "/";
#endif
  }

  static string_type dots(std::size_t count) {
    return string_type(count, value_type('.'));
  }

  static path of(string_type text) {
    path out;
    out.text_ = std::move(text);
    return out;
  }

  static path from_utf8(std::string_view text) {
#ifdef _WIN32
    const std::u16string wide = detail::utf8_to_utf16(text);
    return of(std::wstring(wide.begin(), wide.end()));
#else
    return of(std::string(text));
#endif
  }

  // Is this part the root, rather than a name under it?
  bool out_of_relative(const string_type &name, Roots root) const {
    return (root.name && name == text_.substr(0, root.name)) ||
           (root.directory > root.name && name.size() == 1 &&
            is_separator(name.front()));
  }

  Roots roots() const {
    Roots root;
#ifdef _WIN32
    if (text_.size() >= 2 && is_separator(text_[0]) &&
        is_separator(text_[1])) {
      // \\server\share is the root name, whole. Anything shorter is a
      // directory with no name in front of it.
      std::size_t at = 2;
      const auto name = [&] {
        const std::size_t sep = text_.find_first_of(separators(), at);
        const std::size_t end =
            sep == string_type::npos ? text_.size() : sep;
        const bool any = end > at;
        at = end;
        return any;
      };
      if (name() && at < text_.size()) {
        at++;
        if (name())
          root.name = at;
      }
    } else if (text_.size() >= 2 && text_[1] == L':' &&
               ((text_[0] >= L'a' && text_[0] <= L'z') ||
                (text_[0] >= L'A' && text_[0] <= L'Z'))) {
      root.name = 2;
    }
#endif
    root.directory = root.name;
    while (root.directory < text_.size() &&
           is_separator(text_[root.directory]))
      root.directory++;
    return root;
  }

  friend struct std::hash<path>;
};

struct file_time_type {
  std::int64_t nanoseconds = 0; // since the epoch, as the file reports it

  bool operator==(const file_time_type &) const = default;
  auto operator<=>(const file_time_type &) const = default;
};

enum class directory_options {
  none = 0,
  follow_directory_symlink = 1,
  skip_permission_denied = 2
};

inline directory_options operator|(directory_options a, directory_options b) {
  return static_cast<directory_options>(static_cast<int>(a) |
                                        static_cast<int>(b));
}

namespace detail {

inline std::error_code errno_error(int value = errno) {
  return {value, std::generic_category()};
}

struct Status {
  bool regular = false;
  bool directory = false;
  bool symlink = false;
  std::int64_t modified_ns = 0;
};

#ifdef _WIN32
struct FileTime {
  unsigned long low;
  unsigned long high;
};
struct FileInformation {
  unsigned long attributes;
  FileTime created;
  FileTime accessed;
  FileTime written;
  unsigned long volume;
  unsigned long size_high;
  unsigned long size_low;
  unsigned long links;
  unsigned long index_high;
  unsigned long index_low;
};

inline std::error_code win32_error() {
  return {static_cast<int>(::GetLastError()), std::system_category()};
}

inline void *open_handle(const path &p) {
  // No access asked for, and backup semantics so a directory opens too.
  return ::CreateFileW(p.c_str(), 0, 0x1 | 0x2 | 0x4, nullptr, 3, 0x02000000,
                       nullptr);
}
#endif

inline bool status_of(const path &p, bool follow, Status &out,
                      std::error_code &ec) {
  ec.clear();
  if (p.empty()) {
    ec = errno_error(ENOENT);
    return false;
  }
#ifdef _WIN32
  const unsigned long attributes = ::GetFileAttributesW(p.c_str());
  if (attributes == 0xFFFFFFFF) {
    ec = win32_error();
    return false;
  }
  out.symlink = (attributes & 0x400) != 0; // a reparse point
  out.directory = (attributes & 0x10) != 0;
  out.regular = !out.directory;
  if (follow) {
    // The attributes are the link's own, which is what makes a dangling
    // one look present. The CRT walks to the target.
    struct __stat64 found {};
    if (::_wstat64(p.c_str(), &found) != 0) {
      ec = errno_error();
      return false;
    }
    out.regular = (found.st_mode & _S_IFMT) == _S_IFREG;
    out.directory = (found.st_mode & _S_IFMT) == _S_IFDIR;
    out.modified_ns = static_cast<std::int64_t>(found.st_mtime) * 1000000000;
  }
  return true;
#else
  struct stat found {};
  if ((follow ? ::stat(p.c_str(), &found) : ::lstat(p.c_str(), &found)) != 0) {
    ec = errno_error();
    return false;
  }
  out.regular = S_ISREG(found.st_mode);
  out.directory = S_ISDIR(found.st_mode);
  out.symlink = S_ISLNK(found.st_mode);
#ifdef __APPLE__
  out.modified_ns = static_cast<std::int64_t>(found.st_mtimespec.tv_sec) *
                        1000000000 +
                    found.st_mtimespec.tv_nsec;
#else
  out.modified_ns =
      static_cast<std::int64_t>(found.st_mtim.tv_sec) * 1000000000 +
      found.st_mtim.tv_nsec;
#endif
  return true;
#endif
}

inline bool list_directory(const path &dir, std::vector<path> &out,
                           std::error_code &ec) {
  ec.clear();
  out.clear();
#ifdef _WIN32
  Status status;
  if (!status_of(dir, true, status, ec))
    return false;
  if (!status.directory) {
    ec = errno_error(ENOTDIR);
    return false;
  }
  _wfinddata_t found{};
  const std::wstring pattern = (dir / path(L"*")).native();
  const intptr_t handle = ::_wfindfirst(pattern.c_str(), &found);
  if (handle == -1) {
    if (errno == ENOENT)
      return true; // an empty directory
    ec = errno_error();
    return false;
  }
  do {
    if (std::wstring_view(found.name) != L"." &&
        std::wstring_view(found.name) != L"..")
      out.push_back(dir / path(found.name));
  } while (::_wfindnext(handle, &found) == 0);
  ::_findclose(handle);
  return true;
#else
  DIR *opened = ::opendir(dir.c_str());
  if (!opened) {
    ec = errno_error();
    return false;
  }
  while (true) {
    errno = 0;
    const dirent *entry = ::readdir(opened);
    if (!entry) {
      if (errno)
        ec = errno_error();
      break;
    }
    if (std::string_view(entry->d_name) != "." &&
        std::string_view(entry->d_name) != "..")
      out.push_back(dir / path(entry->d_name));
  }
  ::closedir(opened);
  return !ec;
#endif
}

inline bool make_directory(const path &p, std::error_code &ec) {
#ifdef _WIN32
  if (::_wmkdir(p.c_str()) == 0)
    return true;
#else
  if (::mkdir(p.c_str(), 0777) == 0)
    return true;
#endif
  ec = errno_error();
  return false;
}

} // namespace detail

inline bool exists(const path &p, std::error_code &ec) {
  detail::Status status;
  if (detail::status_of(p, true, status, ec))
    return true;
  if (ec == std::errc::no_such_file_or_directory ||
      ec == std::errc::not_a_directory)
    ec.clear(); // missing is an answer, not an error
  return false;
}

inline bool exists(const path &p) {
  std::error_code ec;
  return exists(p, ec);
}

inline bool is_regular_file(const path &p, std::error_code &ec) {
  detail::Status status;
  return detail::status_of(p, true, status, ec) && status.regular;
}

inline bool is_directory(const path &p, std::error_code &ec) {
  detail::Status status;
  return detail::status_of(p, true, status, ec) && status.directory;
}

inline bool is_symlink(const path &p, std::error_code &ec) {
  detail::Status status;
  return detail::status_of(p, false, status, ec) && status.symlink;
}

inline file_time_type last_write_time(const path &p, std::error_code &ec) {
#ifdef _WIN32
  // Through a handle, because the CRT's stat counts whole seconds and a
  // theme edited twice in one of them would reload once.
  ec.clear();
  void *handle = detail::open_handle(p);
  if (handle == reinterpret_cast<void *>(-1)) {
    ec = detail::win32_error();
    return {};
  }
  detail::FileTime written{};
  const bool ok = ::GetFileTime(handle, nullptr, nullptr,
                                reinterpret_cast<_FILETIME *>(&written)) != 0;
  ::CloseHandle(handle);
  if (!ok) {
    ec = detail::win32_error();
    return {};
  }
  // FILETIME counts 100ns from 1601, which is 11644473600 seconds early.
  const std::int64_t ticks =
      static_cast<std::int64_t>(written.high) << 32 | written.low;
  return {(ticks - 116444736000000000) * 100};
#else
  detail::Status status;
  if (!detail::status_of(p, true, status, ec))
    return {};
  return {status.modified_ns};
#endif
}

inline path current_path(std::error_code &ec) {
  ec.clear();
#ifdef _WIN32
  std::wstring buffer(512, L'\0');
  while (!::_wgetcwd(buffer.data(), static_cast<int>(buffer.size()))) {
    if (errno != ERANGE) {
      ec = detail::errno_error();
      return {};
    }
    buffer.resize(buffer.size() * 2);
  }
  return path(buffer.c_str());
#else
  std::string buffer(512, '\0');
  while (!::getcwd(buffer.data(), buffer.size())) {
    if (errno != ERANGE) {
      ec = detail::errno_error();
      return {};
    }
    buffer.resize(buffer.size() * 2);
  }
  return path(buffer.c_str());
#endif
}

inline path absolute(const path &p, std::error_code &ec) {
  ec.clear();
  if (p.is_absolute())
    return p;
#ifdef _WIN32
  // The CRT knows what C:foo and \foo are relative to; we do not.
  std::wstring buffer(512, L'\0');
  while (!::_wfullpath(buffer.data(), p.c_str(), buffer.size())) {
    if (errno != ERANGE) {
      ec = detail::errno_error();
      return {};
    }
    buffer.resize(buffer.size() * 2);
  }
  return path(buffer.c_str());
#else
  const path here = current_path(ec);
  return ec ? path{} : here / p;
#endif
}

inline path canonical(const path &p, std::error_code &ec) {
  ec.clear();
#ifdef _WIN32
  void *handle = detail::open_handle(p);
  if (handle == reinterpret_cast<void *>(-1)) {
    ec = detail::win32_error();
    return {};
  }
  std::wstring buffer(512, L'\0');
  unsigned long size = 0;
  while ((size = ::GetFinalPathNameByHandleW(
              handle, buffer.data(),
              static_cast<unsigned long>(buffer.size()), 0)) >= buffer.size())
    buffer.resize(size + 1);
  ::CloseHandle(handle);
  if (!size) {
    ec = detail::win32_error();
    return {};
  }
  std::wstring text(buffer.data(), size);
  if (text.starts_with(L"\\\\?\\UNC\\"))
    text = L"\\\\" + text.substr(8);
  else if (text.starts_with(L"\\\\?\\"))
    text = text.substr(4);
  return path(text);
#else
  char *resolved = ::realpath(p.c_str(), nullptr);
  if (!resolved) {
    ec = detail::errno_error();
    return {};
  }
  path out(resolved);
  std::free(resolved);
  return out;
#endif
}

// The part that exists, with its links followed, and the rest put back on
// lexically. A confined save path is checked against this, so the existing
// part really has to be resolved and not merely tidied.
inline path weakly_canonical(const path &p, std::error_code &ec) {
  ec.clear();
  const path whole = absolute(p, ec);
  if (ec)
    return {};
  path existing = whole;
  std::vector<path> rest;
  while (true) {
    std::error_code probe;
    if (exists(existing, probe))
      break;
    const path parent = existing.parent_path();
    if (parent == existing || parent.empty())
      break;
    if (!existing.filename().empty())
      rest.push_back(existing.filename());
    existing = parent;
  }
  path out = canonical(existing, ec);
  if (ec) {
    ec.clear();
    out = existing;
  }
  for (std::size_t i = rest.size(); i > 0; i--)
    out /= rest[i - 1];
  return out.lexically_normal();
}

inline bool equivalent(const path &a, const path &b, std::error_code &ec) {
  ec.clear();
  std::error_code probe;
  if (!exists(a, probe) || !exists(b, probe)) {
    // Two paths that are not there are not the same file, and saying so is
    // not a status error either.
    ec = std::make_error_code(std::errc::not_supported);
    return false;
  }
#ifdef _WIN32
  const auto identity = [](const path &p, std::uint64_t &volume,
                           std::uint64_t &index) {
    void *handle = detail::open_handle(p);
    if (handle == reinterpret_cast<void *>(-1))
      return false;
    detail::FileInformation info{};
    const bool ok = ::GetFileInformationByHandle(
                        handle,
                        reinterpret_cast<_BY_HANDLE_FILE_INFORMATION *>(&info)) != 0;
    volume = info.volume;
    index = static_cast<std::uint64_t>(info.index_high) << 32 | info.index_low;
    ::CloseHandle(handle);
    return ok;
  };
  std::uint64_t volume_a = 0, index_a = 0, volume_b = 0, index_b = 0;
  if (!identity(a, volume_a, index_a) || !identity(b, volume_b, index_b)) {
    ec = detail::win32_error();
    return false;
  }
  return volume_a == volume_b && index_a == index_b;
#else
  struct stat left {};
  struct stat right {};
  if (::stat(a.c_str(), &left) != 0 || ::stat(b.c_str(), &right) != 0) {
    ec = detail::errno_error();
    return false;
  }
  return left.st_dev == right.st_dev && left.st_ino == right.st_ino;
#endif
}

inline bool create_directory(const path &p, std::error_code &ec) {
  ec.clear();
  std::error_code probe;
  if (is_directory(p, probe))
    return false;
  return detail::make_directory(p, ec);
}

inline bool create_directories(const path &p, std::error_code &ec) {
  ec.clear();
  if (p.empty())
    return false;
  std::vector<path> missing;
  path start = p;
  while (start.filename().empty() && start.parent_path() != start &&
         !start.parent_path().empty())
    start = start.parent_path();
  for (path at = start; !at.empty();) {
    std::error_code probe;
    if (is_directory(at, probe))
      break;
    if (exists(at, probe)) {
      ec = detail::errno_error(ENOTDIR);
      return false;
    }
    missing.push_back(at);
    const path parent = at.parent_path();
    if (parent == at)
      break;
    at = parent;
  }
  bool created = false;
  for (std::size_t i = missing.size(); i > 0; i--) {
    std::error_code made;
    if (detail::make_directory(missing[i - 1], made)) {
      created = true;
      continue;
    }
    std::error_code probe;
    if (!is_directory(missing[i - 1], probe)) {
      ec = made;
      return false;
    }
  }
  return created;
}

inline bool remove(const path &p, std::error_code &ec) {
  ec.clear();
  detail::Status status;
  if (!detail::status_of(p, false, status, ec)) {
    if (ec == std::errc::no_such_file_or_directory ||
        ec == std::errc::not_a_directory)
      ec.clear();
    return false;
  }
  const bool gone =
#ifdef _WIN32
      (status.directory ? ::_wrmdir(p.c_str())
                                           : ::_wremove(p.c_str())) == 0;
#else
      (status.directory ? ::rmdir(p.c_str()) : ::unlink(p.c_str())) == 0;
#endif
  if (!gone)
    ec = detail::errno_error();
  return gone;
}

inline std::uintmax_t remove_all(const path &p, std::error_code &ec) {
  ec.clear();
  detail::Status status;
  if (!detail::status_of(p, false, status, ec)) {
    if (ec == std::errc::no_such_file_or_directory ||
        ec == std::errc::not_a_directory)
      ec.clear();
    return 0;
  }
  std::uintmax_t count = 0;
  if (status.directory && !status.symlink) {
    std::vector<path> entries;
    if (!detail::list_directory(p, entries, ec))
      return 0;
    for (const path &entry : entries) {
      count += remove_all(entry, ec);
      if (ec)
        return count;
    }
  }
  return remove(p, ec) ? count + 1 : count;
}

inline path temp_directory_path(std::error_code &ec) {
  ec.clear();
#ifdef _WIN32
  std::wstring buffer(512, L'\0');
  unsigned long size = 0;
  while ((size = ::GetTempPathW(static_cast<unsigned long>(buffer.size()),
                                buffer.data())) >= buffer.size())
    buffer.resize(size + 1);
  if (!size) {
    ec = detail::win32_error();
    return {};
  }
  return path(std::wstring(buffer.data(), size));
#else
  const char *tmp = std::getenv("TMPDIR");
  return path(tmp && *tmp ? tmp : "/tmp");
#endif
}

class directory_entry {
public:
  directory_entry() = default;

  explicit directory_entry(fs::path p) : path_(std::move(p)) {}

  [[nodiscard]] const fs::path &path() const { return path_; }

  [[nodiscard]] bool is_regular_file(std::error_code &ec) const {
    return fs::is_regular_file(path_, ec);
  }

  [[nodiscard]] bool is_directory(std::error_code &ec) const {
    return fs::is_directory(path_, ec);
  }

  [[nodiscard]] bool is_symlink(std::error_code &ec) const {
    return fs::is_symlink(path_, ec);
  }

  bool operator==(const directory_entry &other) const {
    return path_ == other.path_;
  }

private:
  fs::path path_;
};

namespace detail {

// One walk for both iterators. A flat one is a walk that never descends.
struct Walk {
  struct Level {
    std::vector<path> entries;
    std::size_t at = 0;
  };

  std::vector<Level> stack;
  directory_entry current;
  directory_options options = directory_options::none;
  bool recursive = false;
  bool done = true;

  bool start(const path &dir, std::error_code &ec) {
    std::vector<path> entries;
    if (!list_directory(dir, entries, ec))
      return false;
    stack.push_back({std::move(entries), 0});
    done = false;
    return step(ec, false);
  }

  // Move to the next entry. Descending happens on the way past a directory,
  // so a directory is reported before its contents, as std::filesystem does.
  bool step(std::error_code &ec, bool descend) {
    ec.clear();
    if (descend && recursive && !done) {
      std::error_code probe;
      Status status;
      const bool linked =
          status_of(current.path(), false, status, probe) && status.symlink;
      if (is_directory(current.path(), probe) &&
          (!linked || static_cast<int>(options) &
                          static_cast<int>(
                              directory_options::follow_directory_symlink))) {
        std::vector<path> entries;
        std::error_code listed;
        if (list_directory(current.path(), entries, listed)) {
          if (!entries.empty())
            stack.push_back({std::move(entries), 0});
        } else if (!(static_cast<int>(options) &
                     static_cast<int>(
                         directory_options::skip_permission_denied)) ||
                   (listed != std::errc::permission_denied &&
                    listed != std::errc::operation_not_permitted)) {
          ec = listed;
          done = true;
          return false;
        }
      }
    }
    while (!stack.empty() && stack.back().at >= stack.back().entries.size())
      stack.pop_back();
    if (stack.empty()) {
      done = true;
      current = {};
      return true;
    }
    current = directory_entry(stack.back().entries[stack.back().at++]);
    return true;
  }
};

template <bool Recursive> class walk_iterator {
public:
  walk_iterator() = default;

  walk_iterator(const path &dir, std::error_code &ec)
      : walk_iterator(dir, directory_options::none, ec) {}

  walk_iterator(const path &dir, directory_options options,
                std::error_code &ec) {
    walk_.options = options;
    walk_.recursive = Recursive;
    walk_.start(dir, ec);
  }

  const directory_entry &operator*() const { return walk_.current; }

  const directory_entry *operator->() const { return &walk_.current; }

  walk_iterator &increment(std::error_code &ec) {
    if (!walk_.done)
      walk_.step(ec, true);
    else
      ec.clear();
    return *this;
  }

  walk_iterator &operator++() {
    std::error_code ec;
    return increment(ec);
  }

  bool operator==(const walk_iterator &other) const {
    return walk_.done && other.walk_.done;
  }

  bool operator!=(const walk_iterator &other) const {
    return !(*this == other);
  }

private:
  Walk walk_;
};

} // namespace detail

using directory_iterator = detail::walk_iterator<false>;
using recursive_directory_iterator = detail::walk_iterator<true>;

} // namespace fs
} // namespace afterhours

namespace std {
template <> struct hash<afterhours::fs::path> {
  std::size_t operator()(const afterhours::fs::path &p) const {
    // Over the parts, because that is what equality is over.
    std::size_t value = 14695981039346656037ull;
    for (const auto &part : p.parts()) {
      const std::string text = part.string();
      for (const char c : text) {
        value ^= static_cast<unsigned char>(c);
        value *= 1099511628211ull;
      }
      value ^= 0x9e3779b97f4a7c15ull;
    }
    return value;
  }
};
} // namespace std

#endif

namespace afterhours {

// The C file behind a path, wide on Windows. For a library that wants the
// FILE itself, as stb_image does when it only needs a header.
inline std::FILE *open_binary_file(const fs::path &p, bool writing = false) {
#ifdef _WIN32
  return ::_wfopen(p.c_str(), writing ? L"wb" : L"rb");
#else
  return std::fopen(p.c_str(), writing ? "wb" : "rb");
#endif
}

// A whole file, or nothing. C stdio in both profiles, so no stream header
// is owed by a unit that reads a font, a theme, or a save, and the wide
// spelling on Windows is the one the path already holds. A directory, a
// short read, and a file that is not there are all nothing; an empty file
// is an empty answer.
inline std::optional<std::vector<std::uint8_t>>
read_whole_file(const fs::path &p) {
  std::FILE *file = open_binary_file(p);
  if (!file)
    return std::nullopt;
  std::vector<std::uint8_t> bytes;
  std::uint8_t buffer[16384];
  while (const std::size_t got = std::fread(buffer, 1, sizeof buffer, file))
    bytes.insert(bytes.end(), buffer, buffer + got);
  const bool failed = std::ferror(file) != 0;
  std::fclose(file);
  if (failed)
    return std::nullopt;
  return bytes;
}

inline bool file_is_readable(const fs::path &p) {
  std::FILE *file = open_binary_file(p);
  if (!file)
    return false;
  std::fclose(file);
  return true;
}

// Whole contents, truncating. files::write_string_atomic is the one a save
// wants; this is for an image nobody will resume from.
inline bool write_whole_file(const fs::path &p,
                             const std::vector<std::uint8_t> &bytes) {
  std::FILE *file = open_binary_file(p, true);
  if (!file)
    return false;
  std::size_t done = 0;
  while (done < bytes.size()) {
    const std::size_t wrote =
        std::fwrite(bytes.data() + done, 1, bytes.size() - done, file);
    if (!wrote)
      break;
    done += wrote;
  }
  return std::fclose(file) == 0 && done == bytes.size();
}

} // namespace afterhours
