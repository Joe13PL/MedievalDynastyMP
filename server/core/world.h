// The server's world: the places scripts put into it (objects a player can see marked and use), zones, and the world's
// clock. What a place means is the scripts' business; the server keeps where it is, who sees it, and whether a use of it
// is possible at all. Pure data and geometry: the messages and events are the server's (server/server.cpp).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "../../shared/protocol.h"

namespace mdmp::core {

constexpr size_t kMaxObjects = 20000, kMaxZones = 5000;
constexpr float kMaxShowRange = 20000, kMaxZoneRadius = 1.0e6f;
// how far past its range an object stays shown to a player who has it, so that it does not flicker at the edge
constexpr float kShowSlack = 1.1f;
// A use of an object is judged by where the server last accepted the player: what the player's game saw may be a
// little ahead of that (a tenth of a second at a sprint)
constexpr float kUseSlack = 100;
constexpr double kDayRateLimit = 3600;  // the fastest the world's clock goes: game seconds in a real one

struct WorldObject {
    uint32_t id = 0;  // never used twice
    std::string owner;
    float x = 0, y = 0, z = 0;
    uint16_t dimension = 0;
    float showRange = 3000;  // how near a player is told of it
    float useRange = 250;    // how near it can be used; 0 = never
    bool fallback = false;   // used only when no other place is in reach (a building's, which holds things of its own)
    std::string label, prompt;
};

struct Zone {
    uint32_t id = 0;
    std::string owner;
    float x = 0, y = 0, z = 0, radius = 0;
    int dimension = -1;  // -1: in every one
    bool Holds(float px, float py, float pz, uint16_t in) const {
        const float dx = px - x, dy = py - y, dz = pz - z;
        return (dimension < 0 || dimension == in) && dx * dx + dy * dy + dz * dz <= radius * radius;
    }
};

inline float Distance2(const WorldObject& object, float x, float y, float z) {
    const float dx = object.x - x, dy = object.y - y, dz = object.z - z;
    return dx * dx + dy * dy + dz * dz;
}

inline bool IsCoordinate(float v) { return std::isfinite(v) && std::fabs(v) <= 1.0e8f; }

// Text for a player's screen: no control characters, not longer than the protocol takes, not half a character.
inline bool IsMarkText(const std::string& text, size_t most) {
    return text.size() <= most && CleanText(text) == text;
}

class World {
public:
    // 0 when the object is not one that can be: a place that is no number, ranges out of bounds, bad text, too many.
    uint32_t Add(WorldObject object) {
        if (objects_.size() >= kMaxObjects || !IsCoordinate(object.x) || !IsCoordinate(object.y) || !IsCoordinate(object.z) ||
            !(object.showRange >= 0 && object.showRange <= kMaxShowRange) ||
            !(object.useRange >= 0 && object.useRange <= kMaxUseRange) || !IsMarkText(object.label, kMaxMarkLabel) ||
            !IsMarkText(object.prompt, kMaxMarkPrompt))
            return 0;
        object.id = nextId_++;
        const uint32_t id = object.id;
        objects_.emplace(id, std::move(object));
        return id;
    }
    // Only its owner's. False also when there is none.
    bool Remove(const std::string& owner, uint32_t id) {
        const auto found = objects_.find(id);
        if (found == objects_.end() || found->second.owner != owner) return false;
        objects_.erase(found);
        return true;
    }
    const WorldObject* Find(uint32_t id) const {
        const auto found = objects_.find(id);
        return found == objects_.end() ? nullptr : &found->second;
    }
    size_t Objects() const { return objects_.size(); }

    // What a player at that place is told of: the objects of their dimension within their show range (a little further
    // for those they have already: `has` says), the nearest kMaxShownObjects of them.
    template <class Has>
    std::vector<const WorldObject*> Seen(float x, float y, float z, uint16_t dimension, Has has) const {
        std::vector<std::pair<float, const WorldObject*>> within;
        for (const auto& [id, object] : objects_) {
            if (object.dimension != dimension) continue;
            const float range = object.showRange * (has(id) ? kShowSlack : 1.0f);
            const float d = Distance2(object, x, y, z);
            if (d <= range * range) within.emplace_back(d, &object);
        }
        const size_t count = std::min(within.size(), kMaxShownObjects);
        std::partial_sort(within.begin(), within.begin() + static_cast<std::ptrdiff_t>(count), within.end(),
                          [](const auto& a, const auto& b) { return a.first != b.first ? a.first < b.first : a.second->id < b.second->id; });
        std::vector<const WorldObject*> out;
        out.reserve(count);
        for (size_t i = 0; i < count; i++) out.push_back(within[i].second);
        return out;
    }

    // ---- zones ----
    uint32_t AddZone(Zone zone) {
        if (zones_.size() >= kMaxZones || !IsCoordinate(zone.x) || !IsCoordinate(zone.y) || !IsCoordinate(zone.z) ||
            !(zone.radius > 0 && zone.radius <= kMaxZoneRadius) || zone.dimension < -1 || zone.dimension > 0xFFFF)
            return 0;
        zone.id = nextZone_++;
        const uint32_t id = zone.id;
        zones_.emplace(id, std::move(zone));
        return id;
    }
    bool RemoveZone(const std::string& owner, uint32_t id) {
        const auto found = zones_.find(id);
        if (found == zones_.end() || found->second.owner != owner) return false;
        zones_.erase(found);
        return true;
    }
    const Zone* FindZone(uint32_t id) const {
        const auto found = zones_.find(id);
        return found == zones_.end() ? nullptr : &found->second;
    }
    const std::map<uint32_t, Zone>& Zones() const { return zones_; }

    // everything the owner put there
    void RemoveOwner(const std::string& owner) {
        std::erase_if(objects_, [&](const auto& kv) { return kv.second.owner == owner; });
        std::erase_if(zones_, [&](const auto& kv) { return kv.second.owner == owner; });
    }

private:
    std::map<uint32_t, WorldObject> objects_;
    std::map<uint32_t, Zone> zones_;
    uint32_t nextId_ = 1, nextZone_ = 1;
};

// The buildings scripts put into the world. What may stand where, and what building them takes, is the scripts' business;
// here they are kept, each with the resource that made it.
class Buildings {
public:
    // 0 when it is none that can be, or there are too many.
    uint32_t Add(const std::string& owner, Building building) {
        if (all_.size() >= kMaxBuildings) return 0;
        building.id = next_;
        if (!IsBuilding(building)) return 0;
        next_++;
        all_.emplace(building.id, std::make_pair(owner, std::move(building)));
        return next_ - 1;
    }
    // Only its owner's; nullptr when there is none, it is furniture, or what is built cannot be.
    const Building* SetBuilt(const std::string& owner, uint32_t id, uint64_t built) {
        const auto found = all_.find(id);
        if (found == all_.end() || found->second.first != owner || found->second.second.furniture ||
            built >= (1ull << 63))
            return nullptr;
        found->second.second.built = built;
        return &found->second.second;
    }
    // Only its owner's, and only of that kind: a building's number takes away no furniture.
    bool Remove(const std::string& owner, uint32_t id, bool furniture) {
        const auto found = all_.find(id);
        if (found == all_.end() || found->second.first != owner || found->second.second.furniture != furniture)
            return false;
        all_.erase(found);
        return true;
    }
    // the ids of all the owner's, which are gone with it
    std::vector<uint32_t> RemoveOwner(const std::string& owner) {
        std::vector<uint32_t> gone;
        for (auto it = all_.begin(); it != all_.end();) {
            if (it->second.first == owner) {
                gone.push_back(it->first);
                it = all_.erase(it);
            } else {
                ++it;
            }
        }
        return gone;
    }
    std::vector<Building> All() const {
        std::vector<Building> out;
        out.reserve(all_.size());
        for (const auto& [id, one] : all_) out.push_back(one.second);
        return out;
    }
    const Building* Find(uint32_t id) const {
        const auto found = all_.find(id);
        return found == all_.end() ? nullptr : &found->second.second;
    }
    size_t Count() const { return all_.size(); }

private:
    std::map<uint32_t, std::pair<std::string, Building>> all_;  // id -> owner, building
    uint32_t next_ = 1;                                         // never used twice
};

// The fields scripts put into the world. What is sown and grows on them is the scripts' business; here they are kept,
// each with the resource that made it.
class Fields {
public:
    // 0 when it is none that can be, or there are too many of them or of their squares.
    uint32_t Add(const std::string& owner, Field field) {
        field.id = next_;
        if (all_.size() >= kMaxFields || !IsField(field) || squares_ + field.squares.size() > kMaxFieldSquaresAll) return 0;
        squares_ += field.squares.size();
        next_++;
        all_.emplace(field.id, std::make_pair(owner, std::move(field)));
        return next_ - 1;
    }
    // Only its owner's. nullptr when there is none, or no such square, or what is put in it cannot be; `changed` says
    // whether it is not as it was.
    const Field* SetSquare(const std::string& owner, uint32_t id, size_t square, const FieldSquare& to, bool* changed) {
        const auto found = all_.find(id);
        if (found == all_.end() || found->second.first != owner || square >= found->second.second.squares.size() ||
            !IsFieldSquare(to))
            return nullptr;
        FieldSquare& at = found->second.second.squares[square];
        *changed = !(at == to);
        at = to;
        return &found->second.second;
    }
    // Only its owner's.
    bool Remove(const std::string& owner, uint32_t id) {
        const auto found = all_.find(id);
        if (found == all_.end() || found->second.first != owner) return false;
        squares_ -= found->second.second.squares.size();
        all_.erase(found);
        return true;
    }
    // the ids of all the owner's, which are gone with it
    std::vector<uint32_t> RemoveOwner(const std::string& owner) {
        std::vector<uint32_t> gone;
        for (auto it = all_.begin(); it != all_.end();) {
            if (it->second.first == owner) {
                gone.push_back(it->first);
                squares_ -= it->second.second.squares.size();
                it = all_.erase(it);
            } else {
                ++it;
            }
        }
        return gone;
    }
    std::vector<Field> All() const {
        std::vector<Field> out;
        out.reserve(all_.size());
        for (const auto& [id, one] : all_) out.push_back(one.second);
        return out;
    }
    const Field* Find(uint32_t id, std::string* owner = nullptr) const {
        const auto found = all_.find(id);
        if (found == all_.end()) return nullptr;
        if (owner) *owner = found->second.first;
        return &found->second.second;
    }
    size_t Count() const { return all_.size(); }

private:
    std::map<uint32_t, std::pair<std::string, Field>> all_;  // id -> owner, field
    size_t squares_ = 0;
    uint32_t next_ = 1;  // never used twice
};

// The time of day in the world, in seconds from midnight. While nobody sets it, the clock is off and each player's game
// keeps its own time.
class Clock {
public:
    static constexpr double kDay = 86400;
    static constexpr double kMaxRate = kDayRateLimit;
    // rate: game seconds in a real second; 0 = time stands. False for what cannot be.
    bool Set(const std::string& owner, double seconds, double rate, uint32_t nowMs) {
        if (!(seconds >= 0 && seconds < kDay) || !(rate >= 0 && rate <= kMaxRate)) return false;
        owner_ = owner;
        seconds_ = seconds;
        rate_ = rate;
        at_ = nowMs;
        on_ = true;
        revision_++;
        return true;
    }
    // The calendar goes on beside the time: its own owner (which may be the same). kNoSeason takes it away.
    bool SetCalendar(const std::string& owner, const Calendar& calendar) {
        if (!IsCalendar(calendar)) return false;
        calendarOwner_ = calendar.season == kNoSeason ? std::string() : owner;
        if (calendar == calendar_) return true;
        calendar_ = calendar;
        revision_++;
        return true;
    }
    const Calendar& Date() const { return calendar_; }
    void RemoveOwner(const std::string& owner) {
        if (!calendarOwner_.empty() && calendarOwner_ == owner) {
            calendarOwner_.clear();
            calendar_ = {};
            revision_++;
        }
        if (!on_ || owner_ != owner) return;
        on_ = false;
        revision_++;
    }
    bool On() const { return on_; }
    double Rate() const { return rate_; }
    double At(uint32_t nowMs) const {
        if (!on_) return 0;
        return std::fmod(seconds_ + static_cast<double>(nowMs - at_) / 1000.0 * rate_, kDay);
    }
    uint32_t Revision() const { return revision_; }  // changes whenever players are to hear of it anew

private:
    std::string owner_;
    bool on_ = false;
    double seconds_ = 0, rate_ = 0;
    uint32_t at_ = 0, revision_ = 1;
    Calendar calendar_;
    std::string calendarOwner_;
};

}  // namespace mdmp::core
