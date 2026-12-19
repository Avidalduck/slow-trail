#pragma once
#include <stdbool.h>
void sound_start(void);
void sound_shutter(void);
void sound_weather(float rain,float flash);
void sound_update(float speed, float throttle, bool low, float depth, bool horn, bool winch);
void sound_stop(void);
