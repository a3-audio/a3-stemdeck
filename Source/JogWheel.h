#pragma once

#include <JuceHeader.h>
#include "JogStepper.h"
#include "StemDeckPlayer.h"

// CDJ-style jog wheel.
//  - Top (platter): in vinyl mode, touching holds the record and turning it
//    scratches, forwards or backwards; releasing lets the deck carry on.
//    Without vinyl mode the top acts like the ring.
//  - Ring (outer edge): while playing, turning bends the pitch (nudge);
//    while stopped, it searches through the track.
//  - Mouse wheel: nudge while playing, fine search while stopped.
//  - In the 3D editor while stopped (editorTakesJog), all of it steps the playhead by beats.
// The platter turns with the playhead at 33 1/3 rpm.
class JogWheel : public juce::Component
{
public:
	JogWheel (StemDeckPlayer& player, int deckIndex);

	void setVinylMode (bool shouldUseVinylMode) { vinylMode = shouldUseVinylMode; }

	// Grid Adjust (CDJ-3000): turning moves the beat grid instead of the
	// music -- a whole turn is 100 ms, a mouse wheel notch about 2 ms.
	void setGridMode (bool on) { gridMode = on; repaint(); }
	std::function<void (double seconds)> onGridShift;

	// The 3D editor's jog (plan 12, Task 12.6): while `editorTakesJog` says so and the deck stands,
	// a turn of the ring or the platter and a wheel notch are detents (jog::JogStepper, a notch is
	// one) for `onEditorJog`, which moves the playhead by beats; nothing is searched or scratched.
	// Playing, outside the editor, or in Grid Adjust, the jog does what it always did.
	std::function<bool()> editorTakesJog;
	std::function<void (int detents, bool shift)> onEditorJog;
	void refresh(); // called at UI rate: eases pitch bend back and redraws

	void paint (juce::Graphics& g) override;
	void mouseDown (const juce::MouseEvent& e) override;
	void mouseDrag (const juce::MouseEvent& e) override;
	void mouseUp (const juce::MouseEvent& e) override;
	void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;

	static constexpr double secondsPerRevolution = 1.8; // 33 1/3 rpm

private:
	enum class Touch { none, platter, ring, editor };

	float angleAt (juce::Point<float> p) const;
	bool editorJogs() const;
	void turnEditor (double turns, bool shift);
	juce::Point<float> centre() const { return getLocalBounds().toFloat().getCentre(); }
	float radius() const { return (float) juce::jmin (getWidth(), getHeight()) * 0.5f - 2.0f; }

	StemDeckPlayer& player;
	const int deckIndex;
	bool vinylMode = true;
	bool gridMode = false;
	static constexpr double gridSecondsPerTurn = 0.1;

	Touch touch = Touch::none;
	float lastAngle = 0.0f;
	double lastMoveTime = 0.0;
	double bend = 1.0;
	jog::JogStepper editorStepper;

	JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (JogWheel)
};
