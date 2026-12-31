// The data shown on the panel.  It is made up here: put your own sensor reads in read().
#pragma once
#include <Arduino.h>
#include <math.h>

struct Reading {
    float rpm;        // 0..100, shown on the dial (x100)
    float load;       // 0..100, the chart
    float tempC;      // big digits
    float humidity;   // big digits
};

inline Reading readSensors()
{
    const float t = millis() / 1000.0f;
    Reading r;
    r.rpm      = 50 + 38 * sinf(t * 0.7f) + 8 * sinf(t * 2.9f);
    r.load     = 50 + 30 * sinf(t * 1.1f) + 15 * sinf(t * 4.3f);
    r.tempC    = 22.5f + 2.5f * sinf(t * 0.11f);
    r.humidity = 48 + 6 * sinf(t * 0.07f + 1);
    return r;
}
