#pragma once
// LED status (loop task). Network state sirf SharedState ke snapshot se aata hai -
// LED code kabhi Ethernet/WiFi objects ko seedha nahi chhoota (SPI race nahi).
void ledInit();
void ledService();
