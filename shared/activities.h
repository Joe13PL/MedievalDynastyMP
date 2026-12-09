// What a character is seen doing (PlayerLook's activity): a key of this list, which only says which of the game's own
// third-person animations the others play on it. The server sends the key; the paths stay in the client. The game's
// tables name these animations (DT_PlayerAnimMontages' CraftingTP, the sitting tables, DT_Emotes); a player's body has
// the man's skeleton, a woman's too, so a woman's own variant ("_Fem") is one for the same skeleton.
#pragma once
#include <cstddef>
#include <string_view>

namespace mdmp {

constexpr size_t kMaxActivity = 24;

struct Activity {
    const char* key;
    // under /Game/GFX/Characters/Male/Mature/Animations/, without the object's name: a montage (AM_...) or a sequence;
    // nullptr for "swing" (the held tool's own swing). woman: nullptr = the man's
    const char* man;
    const char* woman;
    bool loop;  // over and over while it lasts (a montage of several parts: the first once, then the last over and over);
                // false: once, then the character walks or stands again
};

constexpr Activity kActivities[] = {
    {"swing", nullptr, nullptr, true},  // the tool in the hand, swung as the game swings it
    {"craft", "Crafting/TP/AM_Crafting_Loop_TP", "Crafting/TP/AM_Crafting_Loop_Fem_TP", true},
    {"cook", "Cooking/TP/AM_Cooking_CauldronWithSpoon_Loop_TP", nullptr, true},
    {"campfire", "Cooking/TP/AM_Cooking_CampfireWithStick_TP", nullptr, true},
    {"stove", "Cooking/TP/AM_Cooking_Stove_TP", nullptr, true},
    {"forge", "Smith/AM_Smith_ForgeWithBellows_TP", "Smith/AM_Smith_ForgeWithBellows_Fem_TP", true},
    {"anvil", "Smith/AM_Smith_Anvil_TP", "Smith/AM_Smith_Anvil_Fem_TP", true},
    {"tailor", "Sewing/AM_Tailor_Sewing_TP", "Sewing/AM_Tailor_Sewing_Fem_TP", true},
    {"loom", "Sewing/AM_Loom_Weaving2_TP", "Sewing/AM_Loom_Weaving2_Fem_TP", true},
    {"spin", "Sewing/AM_SpinningWheel_Spinning2_TP", "Sewing/AM_SpinningWheel_Spinning2_Fem_TP", true},
    {"thresh", "Flail/AM_Flail_Threshing_TP", "Flail/Fem/AM_Flail_Threshing_Fem_TP", true},
    {"quern", "Quern/AM_Quern_Milling_TP", "Quern/AM_Quern_Milling_Fem_TP", true},
    {"carpenter", "Woodshed/AM_Woodshed_PlaningWood_TP", "Woodshed/AM_Woodshed_PlaningWood_Fem_TP", true},
    {"wicker", "Pottery/AM_Wickering_TP", "Pottery/AM_Wickering_Fem_TP", true},
    {"pottery", "Pottery/AM_Pottery_TP", "Pottery/AM_Pottery_Fem_TP", true},
    {"brew", "Alcohol/AM_Brewing_TP", "Alcohol/AM_Brewing_Fem_TP", true},
    {"herbs", "Herbalist/AM_Herbalist_GrindingHerbs_TP", "Herbalist/AM_Herbalist_GrindingHerbs_Fem_TP", true},
    {"well", "Well/AM_Well_TakeWater_TP", "Well/AM_Well_TakeWater_Fem_TP", true},
    {"lumberjack", "Lumberjack/AM_Lumberjack1_NPC", nullptr, true},
    {"sit_ground", "Sit/AM_Sit_Idle_NPC", nullptr, true},
    {"sit", "Sit/On_Stool/AM_Sit_IdleBase_NPC", "Sit/On_Stool/Fem/AM_Sit_Idle_2_Fem", true},
    {"sleep", "Sleeping/TP/Sleep_GoToSleep_G_Player_TP", nullptr, true},
    {"hurt", "Combat/TP/Hit/AM_N_TakeHit_TP", "Combat/TP/Hit/Fem/AM_N_TakeHit_Fem_TP", false},
    {"emote_thanks", "Emotes/AM_Emote_D_ThankYou", "Emotes/Female/AM_Emote_D_ThankYou_Fem", false},
    {"emote_goodjob", "Emotes/AM_Emote_D_GoodJob", "Emotes/Female/AM_Emote_D_GoodJob_Fem", false},
    {"emote_bravo", "Emotes/AM_Emote_D_Bravo", "Emotes/Female/AM_Emote_D_Bravo_Fem", false},
    {"emote_lovely", "Emotes/AM_Emote_D_YouLookLovely", "Emotes/Female/AM_Emote_D_YouLookLovely_Fem", false},
    {"emote_love", "Emotes/AM_Emote_D_ILoveYou", "Emotes/Female/AM_Emote_D_ILoveYou_Fem", false},
    {"emote_sorry", "Emotes/AM_Emote_D_ImSorry", "Emotes/Female/AM_Emote_D_ImSorry_Fem", false},
    {"emote_hello", "Emotes/AM_Emote_D_Hello", "Emotes/Female/AM_Emote_D_Hello_Fem", false},
    {"emote_goodbye", "Emotes/AM_Emote_D_Goodbye", "Emotes/Female/AM_Emote_D_Goodbye_Fem", false},
    {"emote_help", "Emotes/AM_Emote_D_Help", "Emotes/Female/AM_Emote_D_Help_Fem", false},
    {"emote_here", "Emotes/AM_Emote_D_Here", "Emotes/Female/AM_Emote_D_Here_Fem", false},
    {"emote_follow", "Emotes/AM_Emote_D_FollowMe", "Emotes/Female/AM_Emote_D_FollowMe_Fem", false},
    {"emote_protect", "Emotes/AM_Emote_D_ProtectMe", "Emotes/Female/AM_Emote_D_ProtectMe_Fem", false},
    {"emote_stay", "Emotes/AM_Emote_D_StayHere", "Emotes/Female/AM_Emote_D_StayHere_Fem", false},
    {"emote_aside", "Emotes/AM_Emote_D_MoveAside", "Emotes/Female/AM_Emote_D_MoveAside_Fem", false},
    {"emote_attack", "Emotes/AM_Emote_D_Attack", "Emotes/Female/AM_Emote_D_Attack_Fem", false},
    {"emote_fight", "Emotes/AM_Emote_D_FightMeCoward", "Emotes/Female/AM_Emote_D_FightMeCoward_Fem", false},
    {"emote_yes", "Emotes/AM_Emote_D_Yes", "Emotes/Female/AM_Emote_D_Yes_Fem", false},
    {"emote_no", "Emotes/AM_Emote_D_No", "Emotes/Female/AM_Emote_D_No_Fem", false},
    {"emote_hurt", "Emotes/AM_Emote_D_ImHurt", "Emotes/Female/AM_Emote_D_ImHurt_Fem", false},
    {"emote_hungry", "Emotes/AM_Emote_D_INeedSomeFood", "Emotes/Female/AM_Emote_D_INeedSomeFood_Fem", false},
    {"emote_thirsty", "Emotes/AM_Emote_D_ImThirsty", "Emotes/Female/AM_Emote_D_ImThirsty_Fem", false},
    {"emote_rock", "Emotes/AM_Emote_RockPaperScissors_Rock", "Emotes/Female/AM_Emote_RockPaperScissors_Rock_Fem", false},
    {"emote_paper", "Emotes/AM_Emote_RockPaperScissors_Paper", "Emotes/Female/AM_Emote_RockPaperScissors_Paper_Fem", false},
    {"emote_scissors", "Emotes/AM_Emote_RockPaperScissors_Scissors",
     "Emotes/Female/AM_Emote_RockPaperScissors_Scissors_Fem", false},
    {"emote_damn", "Emotes/AM_Emote_D_DamnIt", "Emotes/Female/AM_Emote_D_DamnIt_Fem", false},
    {"emote_party", "Emotes/AM_Emote_Party", "Emotes/Female/AM_Emote_Party_Fem", true},
    {"emote_partyhard", "Emotes/AM_Emote_PartyHard", "Emotes/Female/AM_Emote_PartyHard_Fem", true},
    {"emote_chicken", "Emotes/AM_Emote_Chicken", "Emotes/Female/AM_Emote_Chicken", true},
    {"emote_peekaboo", "Emotes/AM_Emote_Peekaboo", "Emotes/Female/AM_Emote_Peekaboo_Fem", false},
};

inline const Activity* FindActivity(std::string_view key) {
    for (const Activity& activity : kActivities)
        if (key == activity.key) return &activity;
    return nullptr;
}
// A key that can be sent: short, a-z, 0-9 and _. One this client does not know is not shown (an older client).
inline bool IsActivityKey(std::string_view key) {
    if (key.empty() || key.size() > kMaxActivity) return false;
    for (const char c : key)
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
    return true;
}

}  // namespace mdmp
