#include "TextEdit.h"

#include <windows.h>

#include <cwctype>

namespace pebble {

void TextEdit::Clear() {
  text.clear();
  caret = anchor = 0;
}

void TextEdit::SetText(const std::wstring& s) {
  Clear();
  Insert(s);
}

void TextEdit::DeleteSelection() {
  if (!HasSelection()) return;
  const size_t a = SelStart();
  text.erase(a, SelEnd() - a);
  caret = anchor = a;
}

void TextEdit::Insert(const std::wstring& s) {
  std::wstring clean;
  for (wchar_t ch : s) {
    if (ch == L'\r' || ch == L'\n' || ch == L'\t') ch = L' ';
    if (ch < 0x20 || ch == 0x7F) continue;
    clean.push_back(ch);
  }
  DeleteSelection();
  if (text.size() + clean.size() > kMaxLength) clean.resize(kMaxLength - text.size());
  text.insert(caret, clean);
  caret += clean.size();
  anchor = caret;
}

size_t TextEdit::WordLeft(size_t i) const {
  while (i > 0 && std::iswspace(text[i - 1])) --i;
  while (i > 0 && !std::iswspace(text[i - 1])) --i;
  return i;
}

size_t TextEdit::WordRight(size_t i) const {
  while (i < text.size() && !std::iswspace(text[i])) ++i;
  while (i < text.size() && std::iswspace(text[i])) ++i;
  return i;
}

void TextEdit::Backspace(bool word) {
  if (HasSelection()) return DeleteSelection();
  if (caret == 0) return;
  size_t from = word ? WordLeft(caret) : caret - 1;
  if (!word && from > 0 && IS_LOW_SURROGATE(text[from]) && IS_HIGH_SURROGATE(text[from - 1])) --from;
  text.erase(from, caret - from);
  caret = anchor = from;
}

void TextEdit::Delete(bool word) {
  if (HasSelection()) return DeleteSelection();
  if (caret >= text.size()) return;
  size_t to = word ? WordRight(caret) : caret + 1;
  if (!word && to < text.size() && IS_LOW_SURROGATE(text[to])) ++to;
  text.erase(caret, to - caret);
  anchor = caret;
}

void TextEdit::Move(int dir, bool word, bool extend) {
  size_t pos = caret;
  if (!extend && HasSelection() && !word) {
    pos = dir < 0 ? SelStart() : SelEnd();
  } else if (dir < 0 && pos > 0) {
    pos = word ? WordLeft(pos) : pos - 1;
    if (!word && pos > 0 && IS_LOW_SURROGATE(text[pos])) --pos;
  } else if (dir > 0 && pos < text.size()) {
    pos = word ? WordRight(pos) : pos + 1;
    if (!word && pos < text.size() && IS_LOW_SURROGATE(text[pos])) ++pos;
  }
  SetCaret(pos, extend);
}

void TextEdit::Home(bool extend) { SetCaret(0, extend); }
void TextEdit::End(bool extend) { SetCaret(text.size(), extend); }

void TextEdit::SelectAll() {
  anchor = 0;
  caret = text.size();
}

void TextEdit::SetCaret(size_t pos, bool extend) {
  caret = pos > text.size() ? text.size() : pos;
  if (!extend) anchor = caret;
}

}  // namespace pebble
