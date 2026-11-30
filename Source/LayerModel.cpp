// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include "LayerModel.h"

#include <array>

namespace layers
{
	namespace
	{
		struct Layer
		{
			const char* name;
			bool implemented;
		};

		constexpr std::array<Layer, count> all { {
			{ "DECK", false },
			{ "LIBRARY", true },
			{ "STEMS", false },
			{ "3D", true },
			{ "FX", false },
			{ "CLIPS", false },
			{ "SYNC", false },
			{ "SETUP", true },
		} };

		constexpr bool inRange (int index) { return index >= 0 && index < count; }
	}

	const char* LayerModel::name (int index)
	{
		return inRange (index) ? all[(std::size_t) index].name : "";
	}

	bool LayerModel::implemented (int index)
	{
		return inRange (index) && all[(std::size_t) index].implemented;
	}

	int LayerModel::active() const
	{
		return setupOpen ? setupIndex : sheetOpen ? threeDIndex : libraryIndex;
	}

	Effect LayerModel::select (int index) const
	{
		if (! implemented (index) || index == active())
			return Effect::nothing;
		if (index == setupIndex)
			return Effect::openSetup;
		if (setupOpen)
			return Effect::closeSetup;
		return index == threeDIndex ? Effect::openSheet : Effect::closeSheet;
	}

	void LayerModel::sheetChanged (bool open)
	{
		sheetOpen = open;
		if (open)
			setupOpen = false;
	}

	void LayerModel::setupChanged (bool shown)
	{
		setupOpen = shown;
	}
}
