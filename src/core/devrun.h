#ifndef PI_DEVRUN_H
#define PI_DEVRUN_H

#include "game.h"

// bare match runner used for single-game dev builds and `mode=game` autotests.
// the real menus/party flow live in src/screens.
void devrun_default_setup(MatchSetup* s, int count, int humans);
void devrun_start(const GameDef* g, const MatchSetup* s);
struct Scene;
const struct Scene* devrun_scene(const GameDef* g, const MatchSetup* s);

#endif
