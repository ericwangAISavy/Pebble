#pragma once
#include <string>

namespace pebble {

// Single-line edit buffer: caret, selection anchor and the usual editing moves.
struct TextEdit {
  static constexpr size_t kMaxLength = 500;

  std::wstring text;
  size_t caret = 0;
  size_t anchor = 0;

  bool HasSelection() const { return caret != anchor; }
  size_t SelStart() const { return caret < anchor ? caret : anchor; }
  size_t SelEnd() const { return caret < anchor ? anchor : caret; }
  std::wstring Selected() const { return text.substr(SelStart(), SelEnd() - SelStart()); }

  void Clear();
  void SetText(const std::wstring& s);
  void Insert(const std::wstring& s);
  void Backspace(bool word);
  void Delete(bool word);
  void Move(int dir, bool word, bool extend);
  void Home(bool extend);
  void End(bool extend);
  void SelectAll();
  void SetCaret(size_t pos, bool extend);

 private:
  size_t WordLeft(size_t from) const;
  size_t WordRight(size_t from) const;
  void DeleteSelection();
};

}  // namespace pebble
