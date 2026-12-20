#pragma once

#include <functional>

// Polls condition until it holds or a few seconds pass, so a broken thread hand-off fails the test rather than hanging
// it. False if it gave up.
bool WaitUntil(const std::function<bool()>& condition);
