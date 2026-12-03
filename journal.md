# Project Journal

Use the dated headings to record what you tried, what happened, and what you learned.

## 2026-12-03 — Project setup

- What I worked on:
- What worked:
- What I need to try next:

## YYYY-MM-DD — [Add a session title]

- What I worked on:
- What worked:
- What I need to try next:

## YYYY-MM-DD — [Add a session title]

- What I worked on:
- What worked:
- What I need to try next:


## 2026-12-03 — Testing the app

## Problem 1: Page said "Not found"
Problem: My phone could connect to the ESP32 WiFi (HauntedGhost), but the page on the phone said Not found.

Cause: The ESP32 couldn't find the page files. Uploading the code does not upload the data folder (HTML, CSS, JS).

Fix: I ran Build Filesystem Image and then Upload Filesystem Image in PlatformIO to put the files onto the ESP32. The page now loads on my phone.

