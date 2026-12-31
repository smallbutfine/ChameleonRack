--[[
  Setup Chameleon Rack 16ch INSERT Console
  ========================================
  Inline-insert variant of the console template: every track keeps its own
  fader/pan as the mixing path, and the Chameleon Console Rack strip is
  inserted INTO each track's signal flow:

      IN i  (raw signal on channel 1, never reaches the master)
        |  pre-receive send (mono ch 1)
        v
      CHAMELEON INSERT RACK (16 discrete channels, VST3) -> strip i
        |  post-FX return (mono ch i)
        v
      IN i  channel 2  ->  track FX/fader/pan  ->  Master

  How the doubling/feedback problems are avoided (the tricky part):
    * The send to the rack is I_SENDMODE=8 ("pre-receive"): it taps ONLY the
      track's raw items/live input - not the strip return - so there is no
      feedback loop.
    * The track's parent send is limited to channel 2 only
      (C_MAINSEND_OFFS=1, C_MAINSEND_NCH=1), so the raw channel 1 never
      reaches the master; only the processed return does.

  Result: each IN track behaves like a real console channel -
  input -> channel strip insert -> channel fader/pan -> mix bus (master).

  NOTE: keep the material on the IN tracks MONO (mono items, mono record
  input). A stereo item's right channel would land on the return channel.
  For stereo material use the mix-console script instead.

  Requirements: "Chameleon Console Rack.vst3" installed and scanned by
  REAPER (restart REAPER once after installing).

  Usage: Actions -> Show action list -> New action... -> Load ReaScript ->
  select this file -> run it in a NEW/empty project, then save as template.
--]]

local NCH = 16 -- console width (up to 32)

-- Live console behaviour (set to false if you use existing items/other inputs)
local ASSIGN_INPUTS = true  -- IN i  <-  mono hardware input i
local ARM_TRACKS     = true -- record-arm all IN tracks
local INPUT_MONITOR  = true -- record monitoring "normal"

local FX_NAME_CANDIDATES = {
  "VST3: Chameleon Console Rack (smallbutfine)",
  "VST3: Chameleon Console Rack",
  "Chameleon Console Rack",
}

local function msg(s) reaper.ShowConsoleMsg(s .. "\n") end

local function newTrack(idx, name)
  reaper.InsertTrackAtIndex(idx, true)
  local tr = reaper.GetTrack(0, idx)
  reaper.GetSetMediaTrackInfo_String(tr, "P_NAME", name, true)
  return tr
end

local function monoSend(src, dst, srcCh, dstCh, sendMode)
  local send = reaper.CreateTrackSend(src, dst)
  -- I_SRCCHAN/I_DSTCHAN: low bits = 0-based starting channel, bit 1024 = mono
  reaper.SetTrackSendInfo_Value(src, 0, send, "I_SRCCHAN", 1024 + (srcCh - 1))
  reaper.SetTrackSendInfo_Value(src, 0, send, "I_DSTCHAN", 1024 + (dstCh - 1))
  reaper.SetTrackSendInfo_Value(src, 0, send, "I_SENDMODE", sendMode)
  reaper.SetTrackSendInfo_Value(src, 0, send, "D_VOL", 1.0) -- 0 dB
  return send
end

reaper.Undo_BeginBlock()

local first = reaper.CountTracks(0)

-- 1) 16 channel tracks: raw signal on ch 1, strip return on ch 2,
--    parent send limited to ch 2 so only the processed signal is mixed
local ins = {}
for i = 1, NCH do
  local tr = newTrack(first + i - 1, string.format("IN %02d", i))
  reaper.GetSetMediaTrackInfo_String(tr, "C_MAINSEND_OFFS", "1", true)
  reaper.GetSetMediaTrackInfo_String(tr, "C_MAINSEND_NCH", "1", true)
  if ASSIGN_INPUTS then
    reaper.SetMediaTrackInfo_Value(tr, "I_RECINPUT", i - 1) -- mono hardware input i
  end
  if ARM_TRACKS then
    reaper.SetMediaTrackInfo_Value(tr, "I_RECARM", 1)
  end
  if INPUT_MONITOR then
    reaper.SetMediaTrackInfo_Value(tr, "I_RECMON", 1)
  end
  ins[i] = tr
end

-- 2) the insert rack (16 discrete channels, no direct master output)
local rack = newTrack(first + NCH, "CHAMELEON INSERT RACK")
reaper.SetMediaTrackInfo_Value(rack, "I_NCHAN", NCH)
reaper.SetMediaTrackInfo_Value(rack, "B_MAINSEND", 0)

-- 3) insert the rack VST3
local fx = -1
for _, name in ipairs(FX_NAME_CANDIDATES) do
  fx = reaper.TrackFX_AddByName(rack, name, false, -1000) -- always create, first position
  if fx >= 0 then break end
end
if fx < 0 then
  reaper.Undo_EndBlock("Setup Chameleon Rack Insert Console", -1)
  reaper.MB("Could not insert 'Chameleon Console Rack' (VST3).\n\n" ..
            "Install Chameleon Console Rack.vst3 into your VST3 folder and restart REAPER so it gets scanned, then run this script again.",
            "Chameleon Rack setup", 0)
  return
end

-- 4) per-channel insert wiring
for i = 1, NCH do
  -- raw input (pre-receive: strips only the track's own audio) -> strip i
  monoSend(ins[i], rack, 1, i, 8)
  -- strip i output (post-FX) -> back into the same track's return channel 2
  monoSend(rack, ins[i], i, 2, 3)
end

reaper.SetOnlyTrackSelected(rack)
reaper.UpdateArrange()
reaper.Undo_EndBlock("Setup Chameleon Rack Insert Console", -1)

msg("Chameleon Rack INSERT console built:\n" ..
    "  IN 01..IN 16: input -> strip insert (rack ch 1.." .. NCH .. ") -> track fader/pan -> Master\n" ..
    "  (raw signal stays off the master; only the processed channel is mixed)\n" ..
    "Open the FX on the CHAMELEON INSERT RACK track to see the console.")
