#pragma once
// External watchdog (TPL5010). Sirf loop task feed karta hai, aur sirf tab jab net task
// aur BT task dono zinda hon (heartbeat). Koi bhi task atak jaye -> feed band -> hardware reset.
void wdtInit();
void wdtService();
