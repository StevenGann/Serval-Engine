-- % and // by powers of two, which compile to a mask and an arithmetic
-- shift instead of the VM's floored division (docs/lua.md "Operators"):
-- the same results as Lua's for every sign and at the edges of 32 bits, in
-- integers and in fixed point (whose values here are exact in both).
-- diff: frames=10 start=Probe print=1,5,9,10
Probe = object {}

as = { 0, 1, -1, 7, -7, 8, -8, 9, -9, 1023, -1025, 123456789, -98765,
       math.maxinteger, math.mininteger, math.mininteger + 1 }
xs = { 0.0, 0.25, -0.25, 0.5, -0.5, 1.75, -1.75, 5.75, -5.75, 1024.5, -1024.5 }

rest8 = array(16)
quot8 = array(16)
rest1 = array(16)
quot1 = array(16)
rest64 = array(16)
quot2 = array(16)
rest_top = array(16)
quot_top = array(16)
fixed_rest2 = array(11)
fixed_quot2 = array(11)
fixed_rest_half = array(11)
fixed_quot_half = array(11)
mixed_rest = array(16)
mixed_quot = array(16)

function Probe:room_start()
  for i = 1, #as do
    local a = as[i]
    rest8[i] = a % 8
    quot8[i] = a // 8
    rest1[i] = a % 1
    quot1[i] = a // 1
    rest64[i] = a % 64
    quot2[i] = a // 2
    rest_top[i] = a % 1073741824
    quot_top[i] = a // 1073741824
    -- an integer and a fixed-point power of two: fixed point in, whole
    -- numbers out here
    mixed_rest[i] = math.floor((a % 4096) % 0.5)
    mixed_quot[i] = math.floor((a % 4096) // 0.5)
    if i % 2 == 0 then wait(1) end
  end
  for i = 1, #xs do
    local x = xs[i]
    fixed_rest2[i] = math.floor((x % 2) * 4)
    fixed_quot2[i] = math.floor(x // 2)
    fixed_rest_half[i] = math.floor((x % 0.5) * 4)
    fixed_quot_half[i] = math.floor(x // 0.5)
  end
end
