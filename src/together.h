/* together.h - what the app and the service that starts with the car (service/wireless.c) tell each other when a phone comes without a
 * cable. A piece of memory that both have; each writes its own half only. Whether the app runs at all is told by its event "AAProdigy_view". */
#pragma once
#include "util.h"

#define TOGETHER L"AAProdigy_together"
#define AIR_PORT 5288                                  /* where the app listens; the phone is told */
enum { WITH_NOBODY, WITH_CABLE, WITH_AIR };
enum { COMES_NOT, COMES_HOTSPOT, COMES_JOINS, COMES_JOINED, COMES_WIFI_OFF, COMES_NO_WAY, COMES_NO_HOTSPOT,
  COMES_OFF, COMES_SILENT, COMES_NOT_FOUND, COMES_NO_SOURCE, COMES_CALLED, COMES_NO_PHONE };     /* from COMES_OFF on they do not keep the app from looking by itself */
typedef struct {
  volatile u32 listens, session, arrived, tries;       /* the app's: it takes connections at AIR_PORT; WITH_...; how many have come; grows when somebody taps "Force Wi-Fi" */
  u32 unused[4];
  volatile u32 alive, state;                           /* the service's: grows while it runs; COMES_... */
  /* The service's too, for calls. Their sound goes over Bluetooth, never over the cable or Wi-Fi, and only a phone that is told the car's address looks
   * after that connection. car_is: `car` below is there; met: a phone has been in the car's Bluetooth since the service began */
  volatile u32 car_is, met;
  u32 unused2[4];
  /* The service's too: the car's hotspot and its address in Bluetooth, which a phone on the cable is given to keep, see session.c. Only the service
   * knows them, as Bluetooth's library is not for a program that is to end when it is closed. Never in a log. */
  volatile u32 offers;                                 /* 1: the rest is there */
  u32 band;
  char car[20], name[36], key[68];
} together;
