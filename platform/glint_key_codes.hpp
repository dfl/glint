#pragma once

// DOM KeyboardEvent.code of a PC keyboard's scan code (set 1), which is also
// Linux's number for the keys that aren't extended.
inline const char* glint_key_code(unsigned scan, bool extended)
{
  static const char* const kCodes[] = {
    "", "Escape", "Digit1", "Digit2", "Digit3", "Digit4", "Digit5", "Digit6", "Digit7", "Digit8", "Digit9", "Digit0",
    "Minus", "Equal", "Backspace", "Tab", "KeyQ", "KeyW", "KeyE", "KeyR", "KeyT", "KeyY", "KeyU", "KeyI", "KeyO",
    "KeyP", "BracketLeft", "BracketRight", "Enter", "ControlLeft", "KeyA", "KeyS", "KeyD", "KeyF", "KeyG", "KeyH",
    "KeyJ", "KeyK", "KeyL", "Semicolon", "Quote", "Backquote", "ShiftLeft", "Backslash", "KeyZ", "KeyX", "KeyC",
    "KeyV", "KeyB", "KeyN", "KeyM", "Comma", "Period", "Slash", "ShiftRight", "NumpadMultiply", "AltLeft", "Space",
    "CapsLock", "F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "NumLock", "ScrollLock", "Numpad7",
    "Numpad8", "Numpad9", "NumpadSubtract", "Numpad4", "Numpad5", "Numpad6", "NumpadAdd", "Numpad1", "Numpad2",
    "Numpad3", "Numpad0", "NumpadDecimal", "", "", "IntlBackslash", "F11", "F12",
  };
  if (!extended) return scan < sizeof kCodes / sizeof *kCodes ? kCodes[scan] : "";
  switch (scan)
  {
    case 0x1C: return "NumpadEnter";
    case 0x1D: return "ControlRight";
    case 0x35: return "NumpadDivide";
    case 0x38: return "AltRight";
    case 0x47: return "Home";
    case 0x48: return "ArrowUp";
    case 0x49: return "PageUp";
    case 0x4B: return "ArrowLeft";
    case 0x4D: return "ArrowRight";
    case 0x4F: return "End";
    case 0x50: return "ArrowDown";
    case 0x51: return "PageDown";
    case 0x52: return "Insert";
    case 0x53: return "Delete";
    case 0x5B: return "MetaLeft";
    case 0x5C: return "MetaRight";
    default: return "";
  }
}
