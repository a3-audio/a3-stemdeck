# SPDX-FileCopyrightText: 2026 Raphael Eismann
# SPDX-License-Identifier: GPL-3.0-or-later
"""rig-keep-the-screen.sh waits for the deck window by its title. The title is
"StemDeck A" (one window per deck letter) since the decks got letters; the
2026-09 pattern '^StemDeck$' never matched, so every (re)start sat out the full
30 s of the loop in ExecStartPost (measured 2026-11-28)."""
import pathlib
import re
import unittest

SCRIPT = pathlib.Path(__file__).resolve().parents[1] / "rig-keep-the-screen.sh"


def window_pattern():
    match = re.search(r"^WINDOW_TITLE='([^']+)'$", SCRIPT.read_text(), re.MULTILINE)
    assert match, "the script names its window pattern in WINDOW_TITLE='...'"
    return match.group(1)


class WindowTitleTest(unittest.TestCase):
    def test_a_deck_window_matches(self):
        for title in ("StemDeck A", "StemDeck B", "StemDeck"):
            self.assertRegex(title, window_pattern(), title)

    def test_other_windows_do_not_match(self):
        for title in ("A3 Motion", "StemDeck-tests", "My StemDeck A", "StemDecks"):
            self.assertNotRegex(title, window_pattern(), title)

    def test_the_search_uses_the_pattern(self):
        self.assertIn('xdotool search --name "$WINDOW_TITLE"', SCRIPT.read_text())


if __name__ == "__main__":
    unittest.main()
