// Reads the newest workflow run from GitHub's "List workflow runs for a repository" answer
// (GET /repos/{owner}/{repo}/actions/runs?per_page=1) one byte at a time, so the ESP32
// never holds the whole answer (often 10 to 20 KB) in memory.
//
// It tracks JSON nesting and only takes "status" and "conclusion" from the first object in
// the top-level "workflow_runs" array, so fields with the same names deeper down are ignored.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "lamp_state.h"

namespace lamp {

class GhRunsScanner {
 public:
  enum class Result : uint8_t { NeedMore, Found, NoRuns, Error };

  void reset();
  Result feed(const char* data, size_t len);
  Result result() const { return result_; }

  const char* status() const { return status_; }          // e.g. "completed", "in_progress"
  const char* conclusion() const { return conclusion_; }  // e.g. "success", "" when null

  // Maps status and conclusion to what the lamp shows.
  Ci toCi() const;

 private:
  static constexpr size_t kMaxDepth = 32;
  enum class Ctx : uint8_t { Object, Array };
  enum class Lex : uint8_t { Value, InString, StringEscape, StringUnicode, InLiteral };

  Result step(char c);
  void endValue();
  void onStringDone();

  Ctx stack_[kMaxDepth] = {};
  size_t depth_ = 0;
  Lex lex_ = Lex::Value;
  bool expectKey_ = false;  // inside an object, the next string is a key
  int unicodeLeft_ = 0;
  char str_[24] = {0};
  size_t strLen_ = 0;
  bool strTruncated_ = false;
  char key_[24] = {0};       // last key read at the current object level
  bool inRunsArray_ = false;
  bool sawRunsKey_ = false;  // "workflow_runs" key at the top level, value not started yet
  int runsArrayDepth_ = -1;
  int runObjectDepth_ = -1;
  bool gotStatus_ = false;
  bool gotConclusion_ = false;
  char status_[24] = {0};
  char conclusion_[24] = {0};
  Result result_ = Result::NeedMore;
};

}  // namespace lamp
