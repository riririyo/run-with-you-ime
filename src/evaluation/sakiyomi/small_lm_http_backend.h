// Copyright 2026 sakiyomi contributors (BSD-3-Clause, same terms as Mozc).
//
// Evaluation harness only (Linux): the small language model through a plain
// llama-server on 127.0.0.1 (POST /completion). The IME on Windows reaches the
// same model through the scorer's named pipe instead.

#ifndef MOZC_EVALUATION_SAKIYOMI_SMALL_LM_HTTP_BACKEND_H_
#define MOZC_EVALUATION_SAKIYOMI_SMALL_LM_HTTP_BACKEND_H_

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "prediction/small_lm.h"

namespace mozc {

class SmallLmHttpBackend : public prediction::SmallLmBackend {
 public:
  explicit SmallLmHttpBackend(int port) : port_(port) {}

  bool IsAvailable() const override {
    std::string body;
    return Http("GET /health HTTP/1.0\r\nHost: 127.0.0.1\r\n\r\n", &body) &&
           body.find("\"ok\"") != std::string::npos;
  }

  bool Complete(const std::string& context, uint32_t /*timeout_msec*/,
                std::string* continuation, bool* timed_out) override {
    *timed_out = false;
    std::string body = "{\"prompt\":\"" + Escape(context) +
                       "\",\"n_predict\":8,\"temperature\":0.0,\"top_k\":1,"
                       "\"stream\":false,\"cache_prompt\":true,"
                       "\"stop\":[\"\\n\"]}";
    std::string request =
        "POST /completion HTTP/1.0\r\nHost: 127.0.0.1\r\n"
        "Content-Type: application/json\r\nContent-Length: " +
        std::to_string(body.size()) + "\r\n\r\n" + body;
    std::string response;
    if (!Http(request, &response)) return false;
    return ExtractContent(response, continuation);
  }

 private:
  bool Http(const std::string& request, std::string* body_out) const {
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return false;
    timeval tv = {10, 0};
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<uint16_t>(port_));
    ::inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
    if (::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
      ::close(fd);
      return false;
    }
    size_t sent = 0;
    while (sent < request.size()) {
      const ssize_t n = ::send(fd, request.data() + sent, request.size() - sent, 0);
      if (n <= 0) {
        ::close(fd);
        return false;
      }
      sent += static_cast<size_t>(n);
    }
    std::string response;
    char buffer[4096];
    for (;;) {
      const ssize_t n = ::recv(fd, buffer, sizeof(buffer), 0);
      if (n <= 0) break;
      response.append(buffer, static_cast<size_t>(n));
    }
    ::close(fd);
    const size_t split = response.find("\r\n\r\n");
    if (response.compare(0, 12, "HTTP/1.0 200") != 0 &&
        response.compare(0, 12, "HTTP/1.1 200") != 0) {
      return false;
    }
    if (split == std::string::npos) return false;
    *body_out = response.substr(split + 4);
    return true;
  }

  static std::string Escape(const std::string& s) {
    std::string out;
    for (const unsigned char c : s) {
      switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
          if (c < 0x20) {
            char buf[8];
            std::snprintf(buf, sizeof(buf), "\\u%04x", c);
            out += buf;
          } else {
            out.push_back(static_cast<char>(c));
          }
      }
    }
    return out;
  }

  static void AppendUtf8(uint32_t cp, std::string* out) {
    if (cp < 0x80) {
      out->push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
      out->push_back(static_cast<char>(0xC0 | (cp >> 6)));
      out->push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
      out->push_back(static_cast<char>(0xE0 | (cp >> 12)));
      out->push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
      out->push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
      out->push_back(static_cast<char>(0xF0 | (cp >> 18)));
      out->push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
      out->push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
      out->push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
  }

  static bool ExtractContent(const std::string& json, std::string* out) {
    const std::string key = "\"content\":\"";
    size_t i = json.find(key);
    if (i == std::string::npos) return false;
    i += key.size();
    out->clear();
    while (i < json.size()) {
      const char c = json[i];
      if (c == '"') return true;
      if (c != '\\') {
        out->push_back(c);
        ++i;
        continue;
      }
      if (++i >= json.size()) return false;
      const char e = json[i++];
      switch (e) {
        case 'n': out->push_back('\n'); break;
        case 'r': out->push_back('\r'); break;
        case 't': out->push_back('\t'); break;
        case 'b': case 'f': break;
        case 'u': {
          if (i + 4 > json.size()) return false;
          uint32_t cp = std::stoul(json.substr(i, 4), nullptr, 16);
          i += 4;
          if (cp >= 0xD800 && cp < 0xDC00 && i + 6 <= json.size() &&
              json[i] == '\\' && json[i + 1] == 'u') {
            const uint32_t low = std::stoul(json.substr(i + 2, 4), nullptr, 16);
            cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
            i += 6;
          }
          AppendUtf8(cp, out);
          break;
        }
        default: out->push_back(e);
      }
    }
    return false;
  }

  int port_;
};

}  // namespace mozc

#endif  // MOZC_EVALUATION_SAKIYOMI_SMALL_LM_HTTP_BACKEND_H_
