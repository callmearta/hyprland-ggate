#pragma once

#include <functional>

void initMainLoopDispatch();
void shutdownMainLoopDispatch();
bool postToMainLoop(std::function<void()> fn);
void postDamageMonitor();
