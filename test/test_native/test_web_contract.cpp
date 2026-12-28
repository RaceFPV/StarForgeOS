// The web page and the control API have to agree.
//
// This walks data/index.html and data/app.js the way a browser would - every
// inline handler, every /api/ URL - and checks each one against the registry
// in src/web/web_api.h, in both directions. A control added to the page with
// no API entry (or an endpoint the page calls that nobody registered) fails
// here, in the host suite, instead of on the bench.
#include <unity.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "web/web_api.h"

namespace {

const char* kRoots[] = {"", "../", "../../", "../../../"};

std::string readText(const std::string& path) {
  FILE* f = fopen(path.c_str(), "rb");
  if (!f) return std::string();
  std::string out;
  char buf[2048];
  size_t n;
  while ((n = fread(buf, 1, sizeof(buf), f)) > 0) out.append(buf, n);
  fclose(f);
  return out;
}

// The native test's working directory is the project root in PlatformIO, but
// do not depend on it: find the tree from wherever the binary was started.
std::string loadDataFile(const char* name) {
  for (const char* root : kRoots) {
    const std::string p = std::string(root) + "data/" + name;
    std::string text = readText(p);
    if (!text.empty()) return text;
  }
  return std::string();
}

bool isIdent(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

// Every inline on* handler in index.html, as a bare function name.
std::vector<std::string> inlineHandlers(const std::string& html) {
  std::vector<std::string> out;
  const char* attrs[] = {"onclick=\"", "onchange=\"", "oninput=\"", "onsubmit=\"", "onkeyup=\""};
  for (const char* attr : attrs) {
    size_t pos = 0;
    while ((pos = html.find(attr, pos)) != std::string::npos) {
      pos += std::strlen(attr);
      size_t end = pos;
      while (end < html.size() && isIdent(html[end])) ++end;
      // Only a direct call (`name(...)`) resolves against window; anything
      // else in an inline attribute is a handler we cannot account for.
      if (end > pos && end < html.size() && html[end] == '(') {
        out.push_back(html.substr(pos, end - pos));
      } else {
        out.push_back(html.substr(pos, end - pos) + "  <- not a direct call");
      }
      pos = end;
    }
  }
  return out;
}

// Every '/api/...' string literal in the page or its script, query stripped.
std::vector<std::string> apiPaths(const std::string& text) {
  std::vector<std::string> out;
  size_t pos = 0;
  while ((pos = text.find("/api/", pos)) != std::string::npos) {
    const char before = pos ? text[pos - 1] : '\0';
    if (before == '\'' || before == '"') {
      size_t end = pos;
      while (end < text.size() && text[end] != '\'' && text[end] != '"' && text[end] != '?') ++end;
      out.push_back(text.substr(pos, end - pos));
    }
    pos += 5;
  }
  return out;
}

}  // namespace

void test_web_contract_files_present(void) {
  const std::string html = loadDataFile("index.html");
  const std::string js = loadDataFile("app.js");
  TEST_ASSERT_TRUE_MESSAGE(!html.empty(), "data/index.html not found from the test working directory");
  TEST_ASSERT_TRUE_MESSAGE(!js.empty(), "data/app.js not found");
  TEST_ASSERT_TRUE(html.find("<title>StarForge Race Timer</title>") != std::string::npos);
}

// One direction: every control in the page has an API entry.
void test_web_contract_every_handler_has_an_action(void) {
  const std::string html = loadDataFile("index.html");
  const std::vector<std::string> handlers = inlineHandlers(html);
  TEST_ASSERT_TRUE(handlers.size() >= 10);
  for (const std::string& h : handlers) {
    TEST_ASSERT_NOT_NULL_MESSAGE(api::findAction(h.c_str()), h.c_str());
  }
}

// The other: every /api/ URL the page calls is a registered path, and every
// registered path is something the page actually calls.
void test_web_contract_paths_match_both_ways(void) {
  const std::string html = loadDataFile("index.html");
  const std::string js = loadDataFile("app.js");
  const std::string page = html + "\n" + js;

  std::vector<std::string> called = apiPaths(page);
  TEST_ASSERT_TRUE(called.size() >= 10);
  for (const std::string& p : called) {
    TEST_ASSERT_TRUE_MESSAGE(api::findAnyActionByPath(p.c_str()) != nullptr, p.c_str());
  }

  for (int i = 0; i < api::kActionCount; ++i) {
    const api::ActionDef& a = api::kActions[i];
    if (!a.path[0]) continue;
    TEST_ASSERT_TRUE_MESSAGE(page.find(a.path) != std::string::npos, a.path);
    // ... and the handler the registry names is the one the page uses.
    TEST_ASSERT_TRUE_MESSAGE(page.find(a.handler) != std::string::npos, a.handler);
  }
}

// Every POST control in the registry is a real route: the firmware registers
// its routes from the same table (web_server.cpp), so this also catches a
// table entry with no method behind it.
void test_web_contract_post_actions_have_unique_routes(void) {
  int posts = 0;
  for (int i = 0; i < api::kActionCount; ++i) {
    const api::ActionDef& a = api::kActions[i];
    if (a.method != api::Method::Post) continue;
    ++posts;
    TEST_ASSERT_TRUE(a.path[0] != '\0');
    TEST_ASSERT_TRUE(std::strncmp(a.path, "/api/", 5) == 0);
    // Only one registry row per (method, path).
    int matches = 0;
    for (int j = 0; j < api::kActionCount; ++j) {
      if (api::kActions[j].method == a.method && std::strcmp(api::kActions[j].path, a.path) == 0) {
        ++matches;
      }
    }
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, matches, a.path);
  }
  TEST_ASSERT_TRUE(posts >= 11);
}

// An edited app.js or style.css outlives a flash for five minutes unless the
// ?v= in index.html moves with it.
void test_web_contract_cache_bust_matches(void) {
  const std::string html = loadDataFile("index.html");
  const size_t a = html.find("/app.js?v=");
  const size_t s = html.find("/style.css?v=");
  TEST_ASSERT_TRUE(a != std::string::npos);
  TEST_ASSERT_TRUE(s != std::string::npos);
  const std::string av = html.substr(html.find("?v=", a) + 3, 2);
  const std::string sv = html.substr(html.find("?v=", s) + 3, 2);
  TEST_ASSERT_EQUAL_STRING_MESSAGE(sv.c_str(), av.c_str(),
                                   "style.css and app.js cache-bust values differ");
  TEST_ASSERT_TRUE(atoi(av.c_str()) >= 19);
}

// Inline handlers resolve against window, so the page's global wrappers must
// actually exist for the controls that need one.
void test_web_contract_global_wrappers_exist(void) {
  const std::string page = loadDataFile("index.html") + "\n" + loadDataFile("app.js");
  const char* needed[] = {"function setView(", "function testAudio(", "function startRace()",
                          "function stopRace()", "function clearLaps()"};
  for (const char* n : needed) {
    TEST_ASSERT_TRUE_MESSAGE(page.find(n) != std::string::npos, n);
  }
}

// The boot "How many pilots?" prompt is the touchscreen welcome's mirror: the
// same 1-8 buttons, the same "don't ask again" box, raised from the same
// per-boot flag (/api/status pilots_pending), and it posts ask=0 when the box
// is ticked. Losing any of these leaves the two UIs asking different things.
void test_web_contract_boot_prompt_matches_welcome(void) {
  const std::string html = loadDataFile("index.html");
  const std::string js = loadDataFile("app.js");
  TEST_ASSERT_TRUE(html.find("id=\"pilotWelcomeRemember\"") != std::string::npos);
  TEST_ASSERT_TRUE(html.find("Don't ask again") != std::string::npos);
  for (int i = 1; i <= 8; ++i) {
    const std::string b = "onclick=\"setPilots(" + std::to_string(i) + ")\"";
    TEST_ASSERT_TRUE_MESSAGE(html.find(b) != std::string::npos, b.c_str());
  }
  TEST_ASSERT_TRUE(js.find("data.pilots_pending") != std::string::npos);
  TEST_ASSERT_TRUE(js.find("pilotWelcomeRemember") != std::string::npos);
  TEST_ASSERT_TRUE(js.find("'&ask=0'") != std::string::npos);
}
