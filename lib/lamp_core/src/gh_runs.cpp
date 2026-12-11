#include "gh_runs.h"

#include <string.h>

namespace lamp {

void GhRunsScanner::reset() { *this = GhRunsScanner(); }

GhRunsScanner::Result GhRunsScanner::feed(const char* data, size_t len) {
  for (size_t i = 0; i < len && result_ == Result::NeedMore; ++i) {
    result_ = step(data[i]);
  }
  return result_;
}

void GhRunsScanner::endValue() {
  // A value inside an object has been read, so the key that named it is used up.
  key_[0] = '\0';
}

void GhRunsScanner::onStringDone() {
  if (depth_ > 0 && stack_[depth_ - 1] == Ctx::Object && expectKey_) {
    if (strTruncated_) {
      key_[0] = '\0';
    } else {
      memcpy(key_, str_, strLen_ + 1);
    }
    expectKey_ = false;
    return;
  }
  if (runObjectDepth_ >= 0 && static_cast<int>(depth_) == runObjectDepth_ && !strTruncated_) {
    if (strcmp(key_, "status") == 0) {
      memcpy(status_, str_, strLen_ + 1);
      gotStatus_ = true;
    } else if (strcmp(key_, "conclusion") == 0) {
      memcpy(conclusion_, str_, strLen_ + 1);
      gotConclusion_ = true;
    }
  }
  endValue();
}

GhRunsScanner::Result GhRunsScanner::step(char c) {
  switch (lex_) {
    case Lex::InString:
      if (c == '"') {
        lex_ = Lex::Value;
        onStringDone();
        return Result::NeedMore;
      }
      if (c == '\\') {
        lex_ = Lex::StringEscape;
        return Result::NeedMore;
      }
      if (static_cast<unsigned char>(c) < 0x20) return Result::Error;
      break;
    case Lex::StringEscape:
      if (c == 'u') {
        lex_ = Lex::StringUnicode;
        unicodeLeft_ = 4;
        c = '?';
        break;
      }
      if (strchr("\"\\/bfnrt", c) == nullptr || c == '\0') return Result::Error;
      lex_ = Lex::InString;
      break;
    case Lex::StringUnicode: {
      bool hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
      if (!hex) return Result::Error;
      if (--unicodeLeft_ == 0) lex_ = Lex::InString;
      return Result::NeedMore;
    }
    case Lex::InLiteral: {
      bool part = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '+' || c == 'E';
      if (part) {
        if (strLen_ < sizeof(str_) - 1) str_[strLen_++] = c;
        return Result::NeedMore;
      }
      str_[strLen_] = '\0';
      if (runObjectDepth_ >= 0 && static_cast<int>(depth_) == runObjectDepth_ && strcmp(key_, "conclusion") == 0 &&
          strcmp(str_, "null") == 0) {
        conclusion_[0] = '\0';
        gotConclusion_ = true;
      }
      endValue();
      lex_ = Lex::Value;
      return step(c);  // the byte that ended the literal is structural or whitespace
    }
    case Lex::Value:
      switch (c) {
        case ' ': case '\t': case '\r': case '\n': case ':':
          return Result::NeedMore;
        case '"':
          lex_ = Lex::InString;
          strLen_ = 0;
          strTruncated_ = false;
          str_[0] = '\0';
          return Result::NeedMore;
        case ',':
          if (depth_ > 0 && stack_[depth_ - 1] == Ctx::Object) expectKey_ = true;
          return Result::NeedMore;
        case '{':
        case '[': {
          if (depth_ == 0 && c != '{') return Result::Error;
          if (depth_ >= kMaxDepth) return Result::Error;
          bool opensRunsArray = c == '[' && depth_ == 1 && strcmp(key_, "workflow_runs") == 0;
          bool opensFirstRun = c == '{' && runsArrayDepth_ >= 0 && static_cast<int>(depth_) == runsArrayDepth_ &&
                               runObjectDepth_ < 0;
          stack_[depth_++] = c == '{' ? Ctx::Object : Ctx::Array;
          expectKey_ = c == '{';
          key_[0] = '\0';
          if (opensRunsArray) runsArrayDepth_ = static_cast<int>(depth_);
          if (opensFirstRun) runObjectDepth_ = static_cast<int>(depth_);
          return Result::NeedMore;
        }
        case '}':
        case ']': {
          if (depth_ == 0) return Result::Error;
          Ctx want = c == '}' ? Ctx::Object : Ctx::Array;
          if (stack_[depth_ - 1] != want) return Result::Error;
          int closing = static_cast<int>(depth_);
          --depth_;
          expectKey_ = false;
          endValue();
          if (closing == runObjectDepth_) return gotStatus_ ? Result::Found : Result::Error;
          if (closing == runsArrayDepth_) return Result::NoRuns;
          if (depth_ == 0) return Result::NoRuns;  // the whole answer had no workflow_runs array
          return Result::NeedMore;
        }
        default:
          if (depth_ == 0) return Result::Error;
          if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-') {
            lex_ = Lex::InLiteral;
            strLen_ = 0;
            str_[strLen_++] = c;
            return Result::NeedMore;
          }
          return Result::Error;
      }
  }

  // Still inside a string: keep the byte if there is room.
  if (strLen_ < sizeof(str_) - 1) {
    str_[strLen_++] = c;
    str_[strLen_] = '\0';
  } else {
    strTruncated_ = true;
  }
  return Result::NeedMore;
}

Ci GhRunsScanner::toCi() const {
  if (result_ != Result::Found) return Ci::Unknown;
  if (strcmp(status_, "completed") != 0) return Ci::Running;
  if (strcmp(conclusion_, "success") == 0) return Ci::Passing;
  if (strcmp(conclusion_, "failure") == 0 || strcmp(conclusion_, "timed_out") == 0 ||
      strcmp(conclusion_, "startup_failure") == 0) {
    return Ci::Failing;
  }
  return Ci::Unknown;  // cancelled, skipped, neutral, action_required, stale
}

}  // namespace lamp
