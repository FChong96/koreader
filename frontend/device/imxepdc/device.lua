local Generic = require("device/generic/device")
local Input = require("device/input")
local ffi = require("ffi")
local lfs = require("libs/libkoreader-lfs")
local logger = require("logger")
require("ffi/linux_input_h")

local Device = Generic:extend{
    model = "NXP i.MX8ULP EVK EPDC",
    isTouchDevice = function() return true end,
    hasBattery = function() return false end,
    display_dpi = 212,
}

function Device:init()
    self.screen = require("device/imxepdc/framebuffer"):new{device = self, debug = logger.dbg}
    self.input = Input:new{device = self}
    self.powerd = require("device/generic/powerd"):new{device = self}

    for entry in lfs.dir("/sys/class/input") do
        if entry:match("^event%d+$") then
            local f = io.open("/sys/class/input/" .. entry .. "/device/name", "r")
            local name = f and f:read("*l")
            if f then f:close() end
            if name == "vb3300-foc-touch" then
                local path = "/dev/input/" .. entry
                local axes = self.screen:touchAxes(path)
                local w, h = self.screen:getWidth(), self.screen:getHeight()
                local function scale(value, lo, hi, pixels)
                    return math.max(0, math.min(pixels-1, math.floor((value-lo)*(pixels-1)/(hi-lo)+0.5)))
                end
                self.input:registerEventAdjustHook(function(_, ev)
                    if ev.type ~= ffi.C.EV_ABS then return end
                    if ev.code == ffi.C.ABS_MT_POSITION_X then
                        ev.value = scale(ev.value, axes[0], axes[1], w)
                    elseif ev.code == ffi.C.ABS_MT_POSITION_Y then
                        ev.value = scale(ev.value, axes[2], axes[3], h)
                    end
                end)
                self.input:open(path, name)
                self.touch_path = path
                break
            end
        end
    end
    if not self.touch_path then logger.warn("Elan touchscreen is unavailable") end
    Generic.init(self)
end

return Device
