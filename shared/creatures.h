// What a figure of the server's (createNpc) is seen as when it is an animal (PlayerLook's creature): a key of this list.
// The server sends the key; the client takes the game's own mesh and the animations of its blend space of walking and
// running (the samples of BS_*_WalkRun, found by the research client: client/game/research_animal.cpp). The game's
// animal itself (a Character with its own AI) is never made: the server moves the figure and the client only draws it.
// The server uses the size: how far from its middle a blow still reaches the body.
#pragma once
#include <cstddef>
#include <string_view>

namespace mdmp {

constexpr size_t kMaxCreature = 16;

struct Creature {
    const char* key;
    const char* mesh;  // a skeletal mesh of the game (its package)
    // its animations (packages): standing, walking, trotting (nullptr: none, walking goes on to running) and running
    const char* idle;
    const char* walk;
    const char* trot;
    const char* run;
    // how fast each one goes in the game's animation (cm/s): it is played faster or slower to fit the figure's speed
    float walkSpeed, trotSpeed, runSpeed;
    float radius;  // cm: the body's reach from its middle, for blows
    float lying;   // cm: how far the middle of a body lying on its side is above its feet's place
    // a rider's animations on it (packages of the character's skeleton): sitting still, at the walk, the trot and the run
    // (nullptr: it cannot be ridden), and where the rider's body is from the animal's middle (cm, forward and up)
    const char* riderIdle;
    const char* riderWalk;
    const char* riderTrot;
    const char* riderRun;
    float seatForward, seatUp;
};

inline constexpr Creature kCreatures[] = {
    {"doe", "/Game/GFX/Animals/Doe/SM_Doe", "/Game/GFX/Animals/Deer/Animations/Stand_Breathing_01",
     "/Game/GFX/Animals/Deer/Animations/Loco_Walk", "/Game/GFX/Animals/Deer/Animations/Loco_Trot",
     "/Game/GFX/Animals/Deer/Animations/Loco_Run", 150, 330, 650, 70, 25},
    {"buck", "/Game/GFX/Animals/Deer/SM_Deer", "/Game/GFX/Animals/Deer/Animations/Stand_Breathing_01",
     "/Game/GFX/Animals/Deer/Animations/Loco_Walk", "/Game/GFX/Animals/Deer/Animations/Loco_Trot",
     "/Game/GFX/Animals/Deer/Animations/Loco_Run", 160, 350, 700, 80, 30},
    {"boar", "/Game/GFX/Animals/Boar/SM_Boar", "/Game/GFX/Animals/Boar/Animations/Boar_Idle0",
     "/Game/GFX/Animals/Boar/Animations/Boar_Walk", nullptr, "/Game/GFX/Animals/Boar/Animations/Boar_Run", 120, 0, 500,
     60, 25},
    {"hare", "/Game/GFX/Animals/Rabbit/SM_WildRabbit", "/Game/GFX/Animals/Rabbit/Animations/Wild_rabbit_idle1",
     "/Game/GFX/Animals/Rabbit/Animations/Wild_rabbit_walk", nullptr, "/Game/GFX/Animals/Rabbit/Animations/Wild_rabbit_run",
     60, 0, 450, 25, 8},
    {"wolf", "/Game/GFX/Animals/Wolf/SM_Wolf", "/Game/GFX/Animals/Wolf/Animations/Wolf_IdleC",
     "/Game/GFX/Animals/Wolf/Animations/Wolf_Walk", nullptr, "/Game/GFX/Animals/Wolf/Animations/Wolf_Run", 130, 0, 550,
     55, 20},
    {"horse", "/Game/GFX/Animals/Horse/SM_Horse", "/Game/GFX/Animals/Horse/Animations/Common/Horse_C_Idle_01",
     "/Game/GFX/Animals/Horse/Animations/InPlace/Horse_IP_Walk", "/Game/GFX/Animals/Horse/Animations/InPlace/Horse_IP_Trot",
     "/Game/GFX/Animals/Horse/Animations/InPlace/Horse_IP_Gallop", 131, 310, 722, 100, 60,
     "/Game/GFX/Characters/Male/Mature/Animations/Rider/Common/Rider_Idle01",
     "/Game/GFX/Characters/Male/Mature/Animations/Rider/InPlace/Rider_Walk",
     "/Game/GFX/Characters/Male/Mature/Animations/Rider/InPlace/Rider_Trot",
     "/Game/GFX/Characters/Male/Mature/Animations/Rider/InPlace/Rider_Gallop", 35, 65},
};

inline const Creature* FindCreature(std::string_view key) {
    for (const Creature& one : kCreatures)
        if (key == one.key) return &one;
    return nullptr;
}

inline bool IsCreatureKey(std::string_view key) { return key.size() <= kMaxCreature && FindCreature(key) != nullptr; }

}  // namespace mdmp
