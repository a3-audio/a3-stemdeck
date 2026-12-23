// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include "TwoDeckFixture.h"

#include "DeckPanel.h"

// The lamps of CUE and PLAY on a real panel and player: a3-deck's CueLight says
// steady, blinking or dark, its BeatBlink on which beat.
namespace
{
class DeckLamps : public twodeck::TwoDeckSpatial
{
protected:
	void SetUp() override
	{
		TwoDeckSpatial::SetUp();
		player.setCuePoint (0.0);
		player.setPosition (1.0);   // stands away from the cue: CUE blinks
		StemSet set;
		set.name = "noise";
		for (int s = 0; s < twodeck::stems; ++s)
			set.files[(size_t) s] = folder.getChildFile ("stem" + juce::String (s) + ".wav");
		ASSERT_EQ (other.load (set), juce::String());
		other.prepareToPlay (twodeck::block, twodeck::rate);
	}

	bool cueLit (double seconds)
	{
		panel.showLamps (seconds);
		return panel.cueKey().getToggleState();
	}

	bool playLit (double seconds)
	{
		panel.showLamps (seconds);
		return panel.playKey().getToggleState();
	}

	juce::ScopedJuceInitialiser_GUI juceInitialiser;
	StemDeckPlayer other { formats };
	juce::AudioThumbnailCache cache { 8 };
	StemThumbnails thumbnails { formats, cache };
	DeckPanel panel { player, thumbnails, 0 };
};
}

TEST_F (DeckLamps, CueBlinksAt120WithoutAGrid)
{
	EXPECT_TRUE (cueLit (10.1));
	EXPECT_TRUE (cueLit (10.4)) << "one beat on";
	EXPECT_FALSE (cueLit (10.6));
	EXPECT_FALSE (cueLit (10.9)) << "one beat off";
	EXPECT_TRUE (cueLit (11.1));
}

TEST_F (DeckLamps, CueBlinksAtTheTracksOwnTempoAsPlayed)
{
	player.setBeatGrid ({ 60.0, 0.0 });
	EXPECT_TRUE (cueLit (10.9));
	EXPECT_FALSE (cueLit (11.1));
	player.setSpeed (1.5);   // 90 BPM
	EXPECT_TRUE (cueLit (8.6)) << "beat 12.9";
	EXPECT_FALSE (cueLit (8.7)) << "beat 13.05";
}

TEST_F (DeckLamps, CueBlinksOnTheOtherDecksBeatWhileItPlays)
{
	panel.setOtherDeck (&other);
	other.setBeatGrid ({ 120.0, 0.25 });
	other.play();
	other.setPosition (0.5);   // half a beat after its first
	EXPECT_TRUE (cueLit (10.1));
	EXPECT_TRUE (cueLit (10.6)) << "the clock no longer counts";
	other.setPosition (1.0);   // its second beat
	EXPECT_FALSE (cueLit (10.1));
	panel.refresh();
	EXPECT_FALSE (panel.cueKey().getToggleState()) << "the UI's own refresh shows the same";
	other.setPosition (1.5);
	panel.refresh();
	EXPECT_TRUE (panel.cueKey().getToggleState());

	other.pause();
	other.setPosition (1.0);
	EXPECT_TRUE (cueLit (10.1)) << "it stands: the clock again";
}

TEST_F (DeckLamps, CueIsSteadyOnTheCueAndWhileHeldAndDarkWhilePlaying)
{
	player.setPosition (0.0);
	EXPECT_TRUE (cueLit (10.1));
	EXPECT_TRUE (cueLit (10.6));

	panel.cuePressed();
	ASSERT_TRUE (player.isPlaying()) << "held on the cue: the preview";
	EXPECT_TRUE (cueLit (10.6));
	panel.cueReleased();
	EXPECT_FALSE (player.isPlaying());

	player.play();
	EXPECT_FALSE (cueLit (10.1));
	EXPECT_FALSE (cueLit (10.6));
}

TEST_F (DeckLamps, PlayIsSteadyWhilePlayingAndBlinksOnTheBeatInPause)
{
	EXPECT_TRUE (playLit (10.1));
	EXPECT_FALSE (playLit (10.6)) << "paused: one beat on, one off";

	player.play();
	EXPECT_TRUE (playLit (10.1));
	EXPECT_TRUE (playLit (10.6));
	panel.refresh();
	EXPECT_TRUE (panel.playKey().getToggleState());
}

// PLAY has not started the deck: a second finger on it still does (CuePlay.h).
TEST_F (DeckLamps, PlayBlinksThroughCuesPreviewAndIsSteadyOnceItPlaysOn)
{
	player.setPosition (0.0);
	panel.cuePressed();
	ASSERT_TRUE (player.isPlaying());
	EXPECT_FALSE (playLit (10.6));

	panel.playPressed();
	EXPECT_TRUE (playLit (10.6)) << "it plays on";
	panel.cueReleased();
	EXPECT_TRUE (playLit (10.6));
}

TEST_F (DeckLamps, NothingIsLitWithoutATrack)
{
	StemDeckPlayer empty { formats };
	DeckPanel bare { empty, thumbnails, 1 };
	for (const auto seconds : { 10.1, 10.6 })
	{
		bare.showLamps (seconds);
		EXPECT_FALSE (bare.cueKey().getToggleState());
		EXPECT_FALSE (bare.playKey().getToggleState());
	}
}
