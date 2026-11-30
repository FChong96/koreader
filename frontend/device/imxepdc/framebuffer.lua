local BB = require("ffi/blitbuffer")
local Framebuffer = require("ffi/framebuffer")
local ffi = require("ffi")
require("ffi/posix_h")

ffi.cdef[[
struct epdc;
int epdc_open(struct epdc **result, int *w, int *h);
int epdc_present(struct epdc *e, const uint8_t *src, int stride,
                 int x, int y, int w, int h, int policy);
int epdc_wait(struct epdc *e);
void epdc_close(struct epdc *e);
int epdc_touch_axes(const char *path, int *limits);
]]
local native = ffi.load("libs/libimxepdc.so")
local Screen = Framebuffer:extend{}
local AUTO, DU, GC16_FULL = 0, 1, 2

local function check(ret)
    if ret < 0 then
        error("i.MX EPDC: " .. ffi.string(ffi.C.strerror(-ret)))
    end
end

function Screen:init()
    local ctx = ffi.new("struct epdc *[1]")
    local size = ffi.new("int[2]")
    check(native.epdc_open(ctx, size, size + 1))
    self.ctx = ffi.gc(ctx[0], native.epdc_close)
    self.bb = BB.new(size[0], size[1], BB.TYPE_BB8)
    self.bb:fill(BB.COLOR_WHITE)
    Framebuffer.init(self)
end

function Screen:present(x, y, w, h, policy)
    local bb = self.full_bb or self.bb
    x, y, w, h = bb:getBoundedRect(x, y, w, h)
    if w <= 0 or h <= 0 then return end
    x, y, w, h = bb:getPhysicalRect(x, y, w, h)
    check(native.epdc_present(self.ctx, ffi.cast("const uint8_t *", bb.data),
        bb.stride, x, y, w, h, policy))
end

function Screen:refreshFullImp(x, y, w, h)
    self:present(x, y, w, h, GC16_FULL)
end

function Screen:refreshPartialImp(x, y, w, h)
    self:present(x, y, w, h, AUTO)
end

function Screen:refreshFastImp(x, y, w, h)
    self:present(x, y, w, h, DU)
end

function Screen:refreshWaitForLastImp()
    check(native.epdc_wait(self.ctx))
end

function Screen:touchAxes(path)
    local axes = ffi.new("int[4]")
    check(native.epdc_touch_axes(path, axes))
    return axes
end

function Screen:close()
    if self.ctx then
        native.epdc_close(ffi.gc(self.ctx, nil))
        self.ctx = nil
    end
    if self.bb then self.bb:free() end
end

return Screen
