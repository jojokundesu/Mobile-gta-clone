// What the game asks of the platform it has been ported to. Included by gridlock.cpp in place of the macOS headers when GAME_PORT is set.
#pragma once
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <string>

#define PORT_SHADOW_SIZE 1024  // texels a side of each of the four sun shadow maps (the Mac build has 2048)
#include "gles.h"
#include "apple2d.h"
#include "prof.h"

// Something the game cannot go on from: tell the player what it was, then stop.
[[noreturn]] void portFail(const std::string &why);
// A stream of 44.1 kHz stereo that asks fill() for the samples, one array a side.
bool portAudioStart(void (*fill)(void *self, float *left, float *right, int frames), void *self);
void portAudioStop();
// The word on the touch button that does what the key does on a keyboard.
std::string portKeyName(const std::string &key);
// The touch controls, drawn over the finished picture.
static void portOverlay();
// The two settings the port adds to the options page.
int portQuality();
void portSetQuality(int q);
bool portShowsRate();
void portShowRate(bool on);
