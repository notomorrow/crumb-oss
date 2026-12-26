// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Text/DiffText.hpp>

#include <Crumb/Common/Text/LineInterner.hpp>
#include <Crumb/Common/Text/TextLines.hpp>

#include <algorithm>
#include <limits>

namespace CR {

namespace {

constexpr int64 kMinTooExpensive = 256;
constexpr int64 kFarthest = std::numeric_limits<int64>::max();

struct Partition
{
	int64 XMid = 0;
	int64 YMid = 0;
	bool bLoMinimal = false;
	bool bHiMinimal = false;
};

struct Subproblem
{
	int64 XOff = 0;
	int64 XLim = 0;
	int64 YOff = 0;
	int64 YLim = 0;
	bool bFindMinimal = false;
};

int64 GetTooExpensive(size_t total_lines, size_t max_cost)
{
	if (max_cost != 0)
	{
		return static_cast<int64>(max_cost);
	}

	int64 too_expensive = 1;

	for (size_t diagonals = total_lines + 3; diagonals != 0; diagonals >>= 2)
	{
		too_expensive <<= 1;
	}

	return std::max(too_expensive, kMinTooExpensive);
}

class MyersSearch
{
public:
	MyersSearch(Span<const uint32> a, Span<const uint32> b, Span<uint8> a_changed, Span<uint8> b_changed, int64 too_expensive)
		: mA(a), mB(b), mAChanged(a_changed), mBChanged(b_changed), mTooExpensive(too_expensive)
	{
		const size_t diagonals = a.Size() + b.Size() + 3;
		mForward.Resize(diagonals);
		mBackward.Resize(diagonals);
	}

	void Run(bool find_minimal)
	{
		Array<Subproblem> stack;
		stack.PushBack(Subproblem{0, static_cast<int64>(mA.Size()), 0, static_cast<int64>(mB.Size()), find_minimal});

		while (!stack.IsEmpty())
		{
			Subproblem problem = stack.Back();
			stack.PopBack();

			while (problem.XOff < problem.XLim && problem.YOff < problem.YLim && mA[problem.XOff] == mB[problem.YOff])
			{
				++problem.XOff;
				++problem.YOff;
			}

			while (problem.XOff < problem.XLim && problem.YOff < problem.YLim && mA[problem.XLim - 1] == mB[problem.YLim - 1])
			{
				--problem.XLim;
				--problem.YLim;
			}

			if (problem.XOff == problem.XLim)
			{
				for (int64 y = problem.YOff; y < problem.YLim; ++y)
				{
					mBChanged[y] = 1;
				}

				continue;
			}

			if (problem.YOff == problem.YLim)
			{
				for (int64 x = problem.XOff; x < problem.XLim; ++x)
				{
					mAChanged[x] = 1;
				}

				continue;
			}

			const Partition part = Split(problem.XOff, problem.XLim, problem.YOff, problem.YLim, problem.bFindMinimal);

			stack.PushBack(Subproblem{part.XMid, problem.XLim, part.YMid, problem.YLim, part.bHiMinimal});
			stack.PushBack(Subproblem{problem.XOff, part.XMid, problem.YOff, part.YMid, part.bLoMinimal});
		}
	}

private:
	Partition Split(int64 xoff, int64 xlim, int64 yoff, int64 ylim, bool find_minimal)
	{
		const int64 offset = static_cast<int64>(mB.Size()) + 1;
		int64* fd = mForward.Data() + offset;
		int64* bd = mBackward.Data() + offset;
		const int64 dmin = xoff - ylim;
		const int64 dmax = xlim - yoff;
		const int64 fmid = xoff - yoff;
		const int64 bmid = xlim - ylim;
		const bool odd = ((fmid - bmid) & 1) != 0;
		int64 fmin = fmid;
		int64 fmax = fmid;
		int64 bmin = bmid;
		int64 bmax = bmid;

		fd[fmid] = xoff;
		bd[bmid] = xlim;

		for (int64 cost = 1;; ++cost)
		{
			if (fmin > dmin)
			{
				fd[--fmin - 1] = -1;
			}
			else
			{
				++fmin;
			}

			if (fmax < dmax)
			{
				fd[++fmax + 1] = -1;
			}
			else
			{
				--fmax;
			}

			for (int64 d = fmax; d >= fmin; d -= 2)
			{
				const int64 low = fd[d - 1];
				const int64 high = fd[d + 1];
				int64 x = low < high ? high : low + 1;
				int64 y = x - d;

				while (x < xlim && y < ylim && mA[x] == mB[y])
				{
					++x;
					++y;
				}

				fd[d] = x;

				if (odd && bmin <= d && d <= bmax && bd[d] <= x)
				{
					return Partition{x, y, true, true};
				}
			}

			if (bmin > dmin)
			{
				bd[--bmin - 1] = kFarthest;
			}
			else
			{
				++bmin;
			}

			if (bmax < dmax)
			{
				bd[++bmax + 1] = kFarthest;
			}
			else
			{
				--bmax;
			}

			for (int64 d = bmax; d >= bmin; d -= 2)
			{
				const int64 low = bd[d - 1];
				const int64 high = bd[d + 1];
				int64 x = low < high ? low : high - 1;
				int64 y = x - d;

				while (xoff < x && yoff < y && mA[x - 1] == mB[y - 1])
				{
					--x;
					--y;
				}

				bd[d] = x;

				if (!odd && fmin <= d && d <= fmax && x <= fd[d])
				{
					return Partition{x, y, true, true};
				}
			}

			if (find_minimal || cost < mTooExpensive)
			{
				continue;
			}

			int64 forward_best_sum = -1;
			int64 forward_best_x = 0;

			for (int64 d = fmax; d >= fmin; d -= 2)
			{
				int64 x = std::min(fd[d], xlim);
				int64 y = x - d;

				if (ylim < y)
				{
					x = ylim + d;
					y = ylim;
				}

				if (forward_best_sum < x + y)
				{
					forward_best_sum = x + y;
					forward_best_x = x;
				}
			}

			int64 backward_best_sum = kFarthest;
			int64 backward_best_x = 0;

			for (int64 d = bmax; d >= bmin; d -= 2)
			{
				int64 x = std::max(xoff, bd[d]);
				int64 y = x - d;

				if (y < yoff)
				{
					x = yoff + d;
					y = yoff;
				}

				if (x + y < backward_best_sum)
				{
					backward_best_sum = x + y;
					backward_best_x = x;
				}
			}

			if ((xlim + ylim) - backward_best_sum < forward_best_sum - (xoff + yoff))
			{
				return Partition{forward_best_x, forward_best_sum - forward_best_x, true, false};
			}

			return Partition{backward_best_x, backward_best_sum - backward_best_x, false, true};
		}
	}

	Span<const uint32> mA;
	Span<const uint32> mB;
	Span<uint8> mAChanged;
	Span<uint8> mBChanged;
	int64 mTooExpensive = 0;
	Array<int64> mForward;
	Array<int64> mBackward;
};

void KeepSharedLines(
	Span<const uint32> lines,
	const Array<uint8>& present_in_other,
	Span<uint8> out_changed,
	Array<uint32>& out_kept,
	Array<size_t>& out_origins)
{
	for (size_t index = 0; index < lines.Size(); ++index)
	{
		if (present_in_other[lines[index]] != 0)
		{
			out_kept.PushBack(lines[index]);
			out_origins.PushBack(index);
		}
		else
		{
			out_changed[index] = 1;
		}
	}
}

Array<DiffEdit> CollectEdits(const Array<uint8>& base_changed, const Array<uint8>& other_changed, size_t prefix)
{
	Array<DiffEdit> edits;
	size_t base_index = 0;
	size_t other_index = 0;

	while (base_index < base_changed.Size() || other_index < other_changed.Size())
	{
		const bool base_is_changed = base_index < base_changed.Size() && base_changed[base_index] != 0;
		const bool other_is_changed = other_index < other_changed.Size() && other_changed[other_index] != 0;

		if (!base_is_changed && !other_is_changed)
		{
			++base_index;
			++other_index;
			continue;
		}

		const size_t base_start = base_index;
		const size_t other_start = other_index;

		while (base_index < base_changed.Size() && base_changed[base_index] != 0)
		{
			++base_index;
		}

		while (other_index < other_changed.Size() && other_changed[other_index] != 0)
		{
			++other_index;
		}

		edits.PushBack(
			DiffEdit{prefix + base_start, base_index - base_start, prefix + other_start, other_index - other_start});
	}

	return edits;
}

Array<DiffEdit> SlideEditsDown(const Array<DiffEdit>& edits, Span<const uint32> base, Span<const uint32> other)
{
	Array<DiffEdit> result;
	result.Reserve(edits.Size());

	size_t next = 0;

	while (next < edits.Size())
	{
		DiffEdit edit = edits[next++];

		for (;;)
		{
			const size_t base_limit = next < edits.Size() ? edits[next].BaseStart : base.Size();
			const size_t other_limit = next < edits.Size() ? edits[next].OtherStart : other.Size();

			if (edit.OtherCount == 0)
			{
				while (edit.BaseStart + edit.BaseCount < base_limit &&
				       base[edit.BaseStart] == base[edit.BaseStart + edit.BaseCount])
				{
					++edit.BaseStart;
					++edit.OtherStart;
				}
			}
			else if (edit.BaseCount == 0)
			{
				while (edit.OtherStart + edit.OtherCount < other_limit &&
				       other[edit.OtherStart] == other[edit.OtherStart + edit.OtherCount])
				{
					++edit.BaseStart;
					++edit.OtherStart;
				}
			}
			else
			{
				break;
			}

			if (next == edits.Size() || edit.BaseStart + edit.BaseCount != edits[next].BaseStart)
			{
				break;
			}

			const DiffEdit& joined = edits[next++];
			edit.BaseCount = joined.BaseStart + joined.BaseCount - edit.BaseStart;
			edit.OtherCount = joined.OtherStart + joined.OtherCount - edit.OtherStart;
		}

		result.PushBack(edit);
	}

	return result;
}

} // namespace

Array<DiffEdit> DiffText(StringView base, StringView other, const DiffSettings& settings)
{
	if (base == other)
	{
		return {};
	}

	LineInterner interner;
	interner.Reserve((std::max(base.Size(), other.Size()) / 32) + 16);
	const TextLines base_lines(base, interner, settings.bIgnoreLineEndingStyle);
	const TextLines other_lines(other, interner, settings.bIgnoreLineEndingStyle);

	return DiffLines(base_lines.GetIds(), other_lines.GetIds(), interner.GetCount(), settings);
}

Array<DiffEdit> DiffLines(Span<const uint32> base, Span<const uint32> other, size_t id_count, const DiffSettings& settings)
{
	size_t prefix = 0;

	while (prefix < base.Size() && prefix < other.Size() && base[prefix] == other[prefix])
	{
		++prefix;
	}

	size_t suffix = 0;

	while (suffix < base.Size() - prefix && suffix < other.Size() - prefix && base[base.Size() - 1 - suffix] == other[other.Size() - 1 - suffix])
	{
		++suffix;
	}

	const Span<const uint32> base_middle = base.Slice(prefix, base.Size() - prefix - suffix);
	const Span<const uint32> other_middle = other.Slice(prefix, other.Size() - prefix - suffix);

	if (base_middle.IsEmpty() && other_middle.IsEmpty())
	{
		return {};
	}

	Array<uint8> base_changed(base_middle.Size(), 0);
	Array<uint8> other_changed(other_middle.Size(), 0);

	if (base_middle.IsEmpty() || other_middle.IsEmpty())
	{
		base_changed.Clear();
		base_changed.Resize(base_middle.Size(), 1);
		other_changed.Clear();
		other_changed.Resize(other_middle.Size(), 1);

		return CollectEdits(base_changed, other_changed, prefix);
	}

	Array<uint8> present_in_base(id_count, 0);
	Array<uint8> present_in_other(id_count, 0);

	for (const uint32 id : base_middle)
	{
		present_in_base[id] = 1;
	}

	for (const uint32 id : other_middle)
	{
		present_in_other[id] = 1;
	}

	Array<uint32> base_kept;
	Array<size_t> base_origins;
	Array<uint32> other_kept;
	Array<size_t> other_origins;
	base_kept.Reserve(base_middle.Size());
	base_origins.Reserve(base_middle.Size());
	other_kept.Reserve(other_middle.Size());
	other_origins.Reserve(other_middle.Size());
	KeepSharedLines(base_middle, present_in_other, Span<uint8>(base_changed), base_kept, base_origins);
	KeepSharedLines(other_middle, present_in_base, Span<uint8>(other_changed), other_kept, other_origins);

	present_in_base = Array<uint8>();
	present_in_other = Array<uint8>();

	Array<uint8> base_kept_changed(base_kept.Size(), 0);
	Array<uint8> other_kept_changed(other_kept.Size(), 0);

	{
		MyersSearch search(
			Span<const uint32>(base_kept),
			Span<const uint32>(other_kept),
			Span<uint8>(base_kept_changed),
			Span<uint8>(other_kept_changed),
			GetTooExpensive(base_kept.Size() + other_kept.Size(), settings.MaxCost));
		search.Run(settings.bMinimal);
	}

	for (size_t index = 0; index < base_kept.Size(); ++index)
	{
		base_changed[base_origins[index]] |= base_kept_changed[index];
	}

	for (size_t index = 0; index < other_kept.Size(); ++index)
	{
		other_changed[other_origins[index]] |= other_kept_changed[index];
	}

	return SlideEditsDown(CollectEdits(base_changed, other_changed, prefix), base, other);
}

} // namespace CR
