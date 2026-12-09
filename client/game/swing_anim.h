// The game's swings of its weapons (docs/plan-v2.md, N10): a holdable item of the game keeps its attacks as lists of
// montages (InitialComboMontages_Male_FP, _Male_TP, _Female_TP); a montage's first slot plays an animation sequence.
// Every one-handed weapon of the game has the same two. Read from an item that is out, or from a class's defaults.
#pragma once
#include <cstdint>
#include <utility>
#include <vector>

#include "unreal.h"

namespace mdmp::game {

constexpr uintptr_t kClassDefaultObject = 0x118;  // UClass::ClassDefaultObject

// montage `k` (counted round) of the list `name` on a holdable item (an instance, or a class's defaults); 0 = none.
// count: how many the list has.
inline uintptr_t SwingMontage(Unreal& unreal, uintptr_t holdable, const char* name, int64_t k, int32_t* count) {
    struct Array {
        uintptr_t data;
        int32_t num, max;
    } list{};
    const int32_t at = holdable ? unreal.PropertyOffset(holdable, name) : -1;
    if (at < 0 || !unreal.Read(holdable + at, &list, sizeof(list)) || !list.data || list.num <= 0 || list.num > 16) {
        if (count) *count = 0;
        return 0;
    }
    if (count) *count = list.num;
    const int64_t index = ((k % list.num) + list.num) % list.num;
    return unreal.Pointer(list.data + sizeof(uintptr_t) * static_cast<size_t>(index));
}

// the first animation of a montage's first slot (FSlotAnimationTrack: FName, FAnimTrack{TArray<FAnimSegment>}), and how
// long it plays; 0 = none
inline uintptr_t SwingSequence(Unreal& unreal, uintptr_t montage, float* length) {
    struct Array {
        uintptr_t data;
        int32_t num, max;
    } tracks{}, segments{};
    const int32_t at = montage ? unreal.PropertyOffset(montage, "SlotAnimTracks") : -1;
    if (at < 0 || !unreal.Read(montage + at, &tracks, sizeof(tracks)) || tracks.num <= 0 || !tracks.data) return 0;
    if (!unreal.Read(tracks.data + 8, &segments, sizeof(segments)) || segments.num <= 0 || !segments.data) return 0;
    struct Segment {
        uintptr_t reference;
        float startPos, start, end, rate;
        int32_t loops;
    } segment{};
    if (!unreal.Read(segments.data, &segment, sizeof(segment))) return 0;
    if (length) *length = segment.end - segment.start;
    return segment.reference;
}

// The animations of a montage's first slot, in the order it plays them, and how long each plays (for the log of what a
// montage holds); empty when it is none.
inline std::vector<std::pair<uintptr_t, float>> MontageSegments(Unreal& unreal, uintptr_t montage) {
    struct Array {
        uintptr_t data;
        int32_t num, max;
    } tracks{}, segments{};
    std::vector<std::pair<uintptr_t, float>> out;
    const int32_t at = montage ? unreal.PropertyOffset(montage, "SlotAnimTracks") : -1;
    if (at < 0 || !unreal.Read(montage + at, &tracks, sizeof(tracks)) || tracks.num <= 0 || !tracks.data) return out;
    if (!unreal.Read(tracks.data + 8, &segments, sizeof(segments)) || segments.num <= 0 || segments.num > 32 ||
        !segments.data)
        return out;
    struct Segment {
        uintptr_t reference;
        float startPos, start, end, rate;
        int32_t loops;
    } segment{};
    for (int32_t i = 0; i < segments.num; i++)
        if (unreal.Read(segments.data + sizeof(Segment) * static_cast<size_t>(i), &segment, sizeof(segment)))
            out.emplace_back(segment.reference, segment.end - segment.start);
    return out;
}

}  // namespace mdmp::game
