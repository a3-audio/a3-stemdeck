#include "MasterDeck.h"

#include <algorithm>

void InstanceMaster::joined (double seconds)
{
	joinedAt = seconds;
	claims.clear();
}

void InstanceMaster::press (double seconds)
{
	master = ! master;
	claimedAt = seconds;
}

void InstanceMaster::take (double seconds)
{
	if (master)
		return;
	master = true;
	claimedAt = seconds;
}

void InstanceMaster::onStatus (int device, bool claimsMaster, double seconds)
{
	if (! claimsMaster)
	{
		claims.erase (device);
		return;
	}

	auto found = claims.find (device);
	if (found != claims.end() && seconds - found->second.last <= silence)
	{
		found->second.last = seconds;
		return;
	}

	// A new claim -- unless heard just after joining: then it was running
	// already, older than any press here, even one made before the join (the
	// link may start on a retry, seconds after MASTER was pressed).
	const auto since = seconds - joinedAt <= joinGrace ? std::min (joinedAt - joinGrace, claimedAt) : seconds;
	claims[device] = { since, seconds };
}

bool InstanceMaster::yieldIfOvertaken (double seconds)
{
	if (! master)
		return false;

	for (const auto& [device, claim] : claims)
		if (seconds - claim.last <= silence && claim.since > claimedAt)
		{
			master = false;
			return true;
		}
	return false;
}
