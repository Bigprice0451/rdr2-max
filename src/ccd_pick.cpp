#include "ccd_pick.hpp"

namespace rdr2max::ccd_pick
{
	int count_bits(uint64_t mask)
	{
		int count = 0;
		for (; mask != 0; mask &= mask - 1)
			++count;
		return count;
	}

	std::optional<Choice> pick(const std::vector<L3> &caches, NoLock *why)
	{
		const auto fail = [why](NoLock reason) -> std::optional<Choice> {
			if (why)
				*why = reason;
			return std::nullopt;
		};
		// The same L3 can be listed more than once; only distinct sharers count.
		std::vector<L3> distinct;
		for (const L3 &cache : caches)
		{
			if (cache.mask == 0)
				continue;
			bool seen = false;
			for (const L3 &other : distinct)
				seen = seen || (other.group == cache.group && other.mask == cache.mask);
			if (!seen)
				distinct.push_back(cache);
		}
		if (distinct.size() < 2)
			return fail(NoLock::SingleCache);
		const L3 *largest = &distinct[0];
		for (const L3 &cache : distinct)
			if (cache.size_bytes > largest->size_bytes)
				largest = &cache;
		for (const L3 &cache : distinct)
			if (&cache != largest && cache.size_bytes * 3 > largest->size_bytes * 2) // other >= largest / 1.5
				return fail(NoLock::SameSize);
		if (largest->group != 0)
			return fail(NoLock::OtherGroup);
		if (why)
			*why = NoLock::None;
		return Choice { largest->mask, largest->size_bytes };
	}
}
