/* ATOM Lite: button, light and radio power (atom.c) */
#pragma once

void atom_start(void);      /* once NVS is up, before the controller */
void atom_power(void);      /* once the controller is enabled, before anything is sent */
