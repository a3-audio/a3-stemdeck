#pragma once

#include <map>

// Which of StemDeck's two decks is master: a3-deck's chooseMaster (MasterChoice.h),
// the one rule StemDeck and A3 Tunes share.

// One deck per instance (-bformat, S4.7): MASTER across instances on the link,
// where no other deck in this process can take it over. Pressed, the deck
// publishes; pressed again, it stops. The newest claim wins: a master that
// hears another player start claiming master after its own press gives it
// up -- the handover the link does not do for us (stemdeck#3). A claim
// already running when this instance joined the link is older than any press
// here, even if it is first heard a moment after the join and the join came
// after the press. A claim not heard
// for `silence` is forgotten. Pure: the times are the caller's.
class InstanceMaster
{
public:
	void joined (double seconds);   // this instance started listening on the link
	void press (double seconds);    // MASTER pressed: on, or off when on
	// The link's handoff (ProLinkTempoMaster): the role handed here, or taken.
	void take (double seconds);
	void drop() { master = false; }
	void onStatus (int device, bool claimsMaster, double seconds);

	// True once, when another player's newer claim takes master from this deck.
	bool yieldIfOvertaken (double seconds);
	bool isMaster() const { return master; }

	static constexpr double joinGrace = 0.5;   // > the 200 ms between status packets
	static constexpr double silence = 2.0;

private:
	struct Claim
	{
		double since = 0.0, last = 0.0;
	};

	bool master = false;
	double claimedAt = 0.0, joinedAt = -1.0e9;
	std::map<int, Claim> claims;
};
