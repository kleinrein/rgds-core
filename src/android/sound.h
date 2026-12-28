// sound.h: Android's sound on the handheld's own output (ALSA's default: the shared mix, so volume, headphones and
// Bluetooth are the menu's). Android's driver (hal.c) connects while something plays; a thread takes 10 ms at a time and
// answers with how much is still ahead of it, which paces Android and keeps films in step.
#pragma once
int sound_open(const char* path); // listen there, for as long as the program runs
