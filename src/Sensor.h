#pragma once
// AM2301B (AHT-series) non-blocking reader. Sirf loop task (Core1) isko chalata hai;
// Wire/I2C par koi aur task nahi jaata. Result sharedPublishSensor() se bahar jaata hai.
void sensorInit();
void sensorService();
