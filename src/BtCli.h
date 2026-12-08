#pragma once
// Bluetooth serial command line (Core0 task). Purane firmware ke commands same hain.
// BT task kabhi network objects nahi chhoota: settings badalta hai + REQ_* request bhejta hai.
void btTask(void *pv);
