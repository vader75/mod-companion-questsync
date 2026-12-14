-- Written by tools/ship_addon.py from CompanionSync.toc. The client's own addon metadata is
-- cached when it builds its addon list, so /reload can keep reporting the version the
-- client saw at login; a .lua file is re-read every time.
local addonName, G = ...

G.BUILD = "2.21.0"
