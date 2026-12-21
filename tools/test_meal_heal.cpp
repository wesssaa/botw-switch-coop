#include "../plugin/overlay/source/program/meal_heal.hpp"

using coop::status::SharedMealGain;

static_assert(SharedMealGain(34, 80, 12) == 12);
static_assert(SharedMealGain(77, 80, 12) == 3);
static_assert(SharedMealGain(80, 80, 12) == 0);
static_assert(SharedMealGain(88, 80, 12) == 0);
