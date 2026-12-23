"""The on-screen CUE key lights like a CDJ's CUE (a3-deck's CueLight.h, unit-tested),
whoever pressed CUE (keyboard, SCS.3d, panel all call DeckPanel::cuePressed()).

What it shows is tested on a real panel (tests/spatial/DeckLamps.cpp); the
wiring round it is read from the source."""

import re
import unittest
from pathlib import Path

SOURCE = Path(__file__).resolve().parents[2] / "Source"
TEXT = (SOURCE / "DeckPanel.cpp").read_text()


def body(name):
    match = re.search(rf"void DeckPanel::{name}\s*\(\)\s*\{{(.*?)\n\}}", TEXT, re.S)
    assert match, name
    return match.group(1)


class CueKeyFollowsTheLight(unittest.TestCase):
    # Held or not is CuePlay's (unit-tested in tests/CuePlay.cpp); the light follows it.
    def test_press_holds_and_updates_the_light(self):
        pressed = body("cuePressed")
        self.assertLess(pressed.index("cuePlay.cueDown"), pressed.index("updateLamps"))

    def test_release_lets_go_and_updates_the_light(self):
        released = body("cueReleased")
        self.assertLess(released.index("cuePlay.cueUp"), released.index("updateLamps"))

    def test_the_light_is_set_without_notification(self):
        self.assertRegex(TEXT, r"cueButton\.setToggleState \(lit, juce::dontSendNotification\)")

    def test_the_ui_refresh_drives_it(self):
        self.assertIn("updateLamps();", body("refresh"))

    def test_lit_colours_are_readable(self):
        self.assertIn("cueButton.setColour (juce::TextButton::buttonOnColourId, Theme::cue)", TEXT)
        self.assertRegex(TEXT, r"cueButton\.setColour \(juce::TextButton::textColourOnId, [^)]+\)")

    # Held while any finger is on it (HoldKey.h), not while juce::Button says down.
    def test_the_screen_key_still_calls_press_once(self):
        wiring = TEXT[TEXT.index("cueButton.onHold"):TEXT.index("cueButton.setColour")]
        self.assertEqual(wiring.count("cuePressed()"), 1)
        self.assertEqual(wiring.count("cueReleased()"), 1)
        self.assertIn("cueButton.onLetGo", wiring)

    def test_the_two_decks_know_each_other(self):
        """CUE blinks on the other deck's beat while that one plays (BeatBlink.h)."""
        main = (SOURCE / "MainComponent.cpp").read_text()
        self.assertIn("decks[(size_t) d]->setOtherDeck (players[(size_t) (1 - d)]);", main)


if __name__ == "__main__":
    unittest.main()
