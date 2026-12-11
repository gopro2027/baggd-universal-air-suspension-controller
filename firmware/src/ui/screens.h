#pragma once

#include <lvgl.h>

void homeCreate(lv_obj_t *parent);
void homeUpdate();

void presetsCreate(lv_obj_t *parent);
void presetsUpdate();
void presetsLeave();

void settingsCreate(lv_obj_t *parent);
void settingsUpdate();
void settingsLeave();
/** Jump straight to the diagnostics page (status bar fault badge). */
void settingsOpenDiagnostics();

/** Full-screen calibration overlay (questions + wizard) on lv_layer_top. */
void calibrationInit();
void calibrationUpdate();
void calibrationOpenQuestions();
bool calibrationVisible();

/** Valve hold buttons call this to send a manual command; returns false if refused locally. */
bool manualPress(uint8_t cornerMask, uint8_t dir, bool longPress);
void manualRelease(uint8_t cornerMask);
/** Close everything (screen change, dim, power key). */
void manualReleaseAll();
