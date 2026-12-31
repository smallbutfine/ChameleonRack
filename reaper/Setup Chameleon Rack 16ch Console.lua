--[[
  Setup Chameleon Rack 16ch Console
  =================================
  Builds a full "real console" routing in the CURRENT REAPER project:

      IN 01 .. IN 16        16 input tracks (raw signal stays off the master)
        |  mono send          each IN track feeds exactly one rack channel
        v
      CHAMELEON RACK       16 discrete channels, hosts the
        |  "Chameleon Console Rack" VST3 -> strip 1..16 process 1:1
        |  8 post-FX stereo-pair sends
        v
      2BUS SUM             sums the 16 processed channels to stereo -> Master

  Requirements:
    * "Chameleon Console Rack.vst3" must be installed in a VST3 folder
      (e.g. %LOCALAPPDATA%\Programs\Common\VST3) and scanned by REAPER
      (restart REAPER once after installing).
    * Run once in a NEW/empty project, then save as your console template.

  Usage:
    Actions -> Show action list -> New action... -> Load ReaScript ->
    select this file -> run "Setup Chameleon Rack 16ch Console".

  Everything is one undo step; each IN track send is 0 dB mono and lands
  on its own strip. The rack channel count follows the bus (16 in = 16
  strips), regardless of how many strips the plugin GUI has loaded.
--]]

local NCH = 16 -- console width (keep in sync with the bus channel count)

-- Console live setup: assign hardware inputs and arm the channels so the
-- desk is "live" like a real console (set to false if you record from
-- existing items or use a different input patch)
local ASSIGN_INPUTS = true  -- IN i  <-  mono hardware input i
local ARM_TRACKS     = true -- record-arm all IN tracks
local INPUT_MONITOR  = true -- record monitoring "normal" (hear through the console)

-- Names REAPER may list the plugin under (first match wins)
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

local function monoSend(src, dst, srcCh, dstCh)
  local send = reaper.CreateTrackSend(src, dst)
  -- I_SRCCHAN/I_DSTCHAN: low bits = starting channel index (0-based),
  -- bit 1024 = mono (verified against the REAPER API docs)
  reaper.SetTrackSendInfo_Value(src, 0, send, "I_SRCCHAN", 1024 + (srcCh - 1))
  reaper.SetTrackSendInfo_Value(src, 0, send, "I_DSTCHAN", 1024 + (dstCh - 1))
  reaper.SetTrackSendInfo_Value(src, 0, send, "D_VOL", 1.0) -- 0 dB
  return send
end

local function pairSend(src, dst, srcPairOffset)
  local send = reaper.CreateTrackSend(src, dst) -- post-FX by default
  reaper.SetTrackSendInfo_Value(src, 0, send, "I_SRCCHAN", srcPairOffset) -- stereo pair
  reaper.SetTrackSendInfo_Value(src, 0, send, "I_DSTCHAN", 0)             -- -> 1:2
  reaper.SetTrackSendInfo_Value(src, 0, send, "D_VOL", 1.0) -- 0 dB
  return send
end

reaper.Undo_BeginBlock()

local first = reaper.CountTracks(0)

-- 1) 16 input tracks
local ins = {}
for i = 1, NCH do
  local tr = newTrack(first + i - 1, string.format("IN %02d", i))
  reaper.SetMediaTrackInfo_Value(tr, "B_MAINSEND", 0) -- raw signal only goes to the rack
  if ASSIGN_INPUTS then
    -- I_RECINPUT: low 10 bits = 0-based start channel, no flag = mono
    reaper.SetMediaTrackInfo_Value(tr, "I_RECINPUT", i - 1)
  end
  if ARM_TRACKS then
    reaper.SetMediaTrackInfo_Value(tr, "I_RECARM", 1)
  end
  if INPUT_MONITOR then
    reaper.SetMediaTrackInfo_Value(tr, "I_RECMON", 1) -- 1 = normal monitoring
  end
  ins[i] = tr
end

-- 2) the rack bus (16 discrete channels)
local rack = newTrack(first + NCH, "CHAMELEON RACK")
reaper.SetMediaTrackInfo_Value(rack, "I_NCHAN", NCH)
reaper.SetMediaTrackInfo_Value(rack, "B_MAINSEND", 0)

-- 3) stereo sum bus
local sum = newTrack(first + NCH + 1, "2BUS SUM")

-- 4) insert the rack VST3
local fx = -1
for _, name in ipairs(FX_NAME_CANDIDATES) do
  fx = reaper.TrackFX_AddByName(rack, name, false, -1000) -- always create, first position
  if fx >= 0 then break end
end
if fx < 0 then
  reaper.Undo_EndBlock("Setup Chameleon Rack 16ch Console", -1)
  reaper.MB("Could not insert 'Chameleon Console Rack' (VST3).\n\n" ..
            "Install Chameleon Console Rack.vst3 into your VST3 folder and restart REAPER so it gets scanned, then run this script again.",
            "Chameleon Rack setup", 0)
  return
end

-- 5) IN i  ->  rack mono channel i  ->  strip i
for i = 1, NCH do
  monoSend(ins[i], rack, 1, i)
end

-- 6) rack output: 8 stereo pairs -> 2BUS SUM (post-FX)
for p = 0, NCH / 2 - 1 do
  pairSend(rack, sum, p * 2)
end

reaper.SetOnlyTrackSelected(rack)
reaper.UpdateArrange()
reaper.Undo_EndBlock("Setup Chameleon Rack 16ch Console", -1)

msg("Chameleon Rack 16ch console built:\n" ..
    "  IN 01..IN 16  ->  CHAMELEON RACK ch 1..16 (strip 1..16)\n" ..
    "  CHAMELEON RACK (post-FX)  ->  2BUS SUM  ->  Master\n" ..
    "Open the FX on the CHAMELEON RACK track to see the console.")
