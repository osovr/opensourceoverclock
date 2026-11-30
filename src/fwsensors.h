// Laptop firmware sensors through Windows' WMI, with no driver: Dell's DDV interface (fan RPM and labelled
// temperatures, most Dell laptops since about 2020) and AWCC (Dell G-series and Alienware: temperatures,
// fan RPM and thermal modes). Every WMI call runs on one background thread, so slow firmware never stalls
// the window. Interface details from the Linux dell-wmi-ddv and alienware-wmi drivers' documentation.
#pragma once
#include "hwdata.h"

// UI thread. want: keep reading (starts the worker the first time). intervalSec: how often.
void fw_sensors_poll(bool want, int intervalSec);
// Copies the latest results. state is BSS_STARTING until the first read finishes.
void fw_sensors_get(BoardSensors& out);
// Queues a thermal mode change (an ID from BoardSensors.prof). Returns a request ID (0 if not queued);
// when BoardSensors.setDone equals it, the change has run and lastSetErr holds its result.
int fw_sensors_set_mode(int id);
// Exit: stops the worker.
void fw_sensors_stop();
// Name of a thermal mode ID, or 0 for IDs OSOVR doesn't offer.
const wchar_t* fw_mode_name(int id);
