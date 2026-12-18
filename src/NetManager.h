#pragma once
// ============================================================================
//  NetManager - Wi-Fi / LAN bring-up, failover, rescue AP, Modbus + web servers.
//  SAARE network objects (WiFi, Ethernet/W5500 SPI, clients, listeners) sirf "net task"
//  ke paas hain. Baaki tasks (BT, loop) sirf SharedState requests (REQ_*) bhejte hain.
// ============================================================================
void netInit();                 // setup() me, tasks start hone se pehle
void netTask(void *pv);         // FreeRTOS task body
void netStep();                 // netTask ki ek iteration (host tests)
