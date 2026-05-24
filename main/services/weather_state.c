#include "weather_state.h"

static float s_temp = -1000.0f;

void weather_state_set_temp(float t) { s_temp = t; }
float weather_state_get_temp(void)   { return s_temp; }
