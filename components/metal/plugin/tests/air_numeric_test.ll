target datalayout = "e-p:64:64:64-i32:32-i64:64-v96:128:128-n8:16:32"
target triple = "air64-apple-ios16.5.0"

declare i32 @air.pack.unorm4x8.v4f32(<4 x float>)
declare <4 x float> @air.unpack.unorm4x8.v4f32(i32)
declare i32 @air.pack.unorm4x8.v4f16(<4 x half>)
declare <4 x half> @air.unpack.unorm4x8.v4f16(i32)
declare i32 @air.pack.snorm4x8.v4f32(<4 x float>)
declare <4 x float> @air.unpack.snorm4x8.v4f32(i32)
declare i32 @air.pack.snorm4x8.v4f16(<4 x half>)
declare <4 x half> @air.unpack.snorm4x8.v4f16(i32)
declare i32 @air.pack.unorm2x16.v2f32(<2 x float>)
declare <2 x float> @air.unpack.unorm2x16.v2f32(i32)
declare i32 @air.pack.unorm2x16.v2f16(<2 x half>)
declare <2 x half> @air.unpack.unorm2x16.v2f16(i32)
declare i32 @air.pack.unorm2x16.v4f32(<4 x float>)
declare i32 @air.pack.unorm2x16.v4f16(<4 x half>)
declare i32 @air.pack.snorm2x16.v2f32(<2 x float>)
declare <2 x float> @air.unpack.snorm2x16.v2f32(i32)
declare i32 @air.pack.snorm2x16.v2f16(<2 x half>)
declare <2 x half> @air.unpack.snorm2x16.v2f16(i32)
declare i32 @air.pack.snorm2x16.v4f32(<4 x float>)
declare i32 @air.pack.snorm2x16.v4f16(<4 x half>)
declare i32 @air.pack.unorm.rgb10a2.v4f32(<4 x float>)
declare <4 x float> @air.unpack.unorm.rgb10a2.v4f32(i32)
declare i32 @air.pack.unorm.rgb10a2.v4f16(<4 x half>)
declare <4 x half> @air.unpack.unorm.rgb10a2.v4f16(i32)
declare i32 @air.pack.snorm.rgb10a2.v4f32(<4 x float>)
declare <4 x float> @air.unpack.snorm.rgb10a2.v4f32(i32)
declare i32 @air.pack.snorm.rgb10a2.v4f16(<4 x half>)
declare <4 x half> @air.unpack.snorm.rgb10a2.v4f16(i32)
declare i32 @air.pack.unorm.rg11b10f.v3f32(<3 x float>)
declare <3 x float> @air.unpack.unorm.rg11b10f.v3f32(i32)
declare i32 @air.pack.unorm.rg11b10f.v3f16(<3 x half>)
declare <3 x half> @air.unpack.unorm.rg11b10f.v3f16(i32)
declare i32 @air.pack.unorm.rg11b10f.v4f32(<4 x float>)
declare i32 @air.pack.unorm.rg11b10f.v4f16(<4 x half>)
declare i32 @air.pack.unorm.rgb9e5.v3f32(<3 x float>)
declare <3 x float> @air.unpack.unorm.rgb9e5.v3f32(i32)
declare i32 @air.pack.unorm.rgb9e5.v3f16(<3 x half>)
declare <3 x half> @air.unpack.unorm.rgb9e5.v3f16(i32)
declare i32 @air.pack.unorm.rgb9e5.v4f32(<4 x float>)
declare i32 @air.pack.unorm.rgb9e5.v4f16(<4 x half>)
declare i32 @air.pack.unorm4x8.srgb.v4f32(<4 x float>)
declare <4 x float> @air.unpack.unorm4x8.srgb.v4f32(i32)
declare i32 @air.pack.unorm4x8.srgb.v4f16(<4 x half>)
declare <4 x half> @air.unpack.unorm4x8.srgb.v4f16(i32)
declare float @air.fast_fmedian3.f32(float, float, float)
declare <4 x float> @air.fast_fmedian3.v4f32(<4 x float>, <4 x float>, <4 x float>)
declare half @air.fast_fmedian3.f16(half, half, half)
declare <4 x half> @air.fast_fmedian3.v4f16(<4 x half>, <4 x half>, <4 x half>)

define void @numeric(ptr addrspace(1) %out) {
  %medf32 = call float @air.fast_fmedian3.f32(float 3.0, float 2.0, float 1.0)
  %medf32.bits = bitcast float %medf32 to i32
  %out0 = getelementptr i32, ptr addrspace(1) %out, i32 0
  store i32 %medf32.bits, ptr addrspace(1) %out0, align 4
  %medv4f32 = call <4 x float> @air.fast_fmedian3.v4f32(<4 x float> <float 3.0, float 1.0, float 2.0, float 5.0>, <4 x float> <float 2.0, float 3.0, float 1.0, float 5.0>, <4 x float> <float 1.0, float 2.0, float 3.0, float 4.0>)
  %medv4f32.lane = extractelement <4 x float> %medv4f32, i32 3
  %medv4f32.lane.bits = bitcast float %medv4f32.lane to i32
  %out1 = getelementptr i32, ptr addrspace(1) %out, i32 1
  store i32 %medv4f32.lane.bits, ptr addrspace(1) %out1, align 4
  %medf16 = call half @air.fast_fmedian3.f16(half 3.0, half 2.0, half 1.0)
  %medf16.bits = bitcast half %medf16 to i16
  %out2 = getelementptr i32, ptr addrspace(1) %out, i32 2
  store i16 %medf16.bits, ptr addrspace(1) %out2, align 4
  %medv4f16 = call <4 x half> @air.fast_fmedian3.v4f16(<4 x half> <half 3.0, half 1.0, half 2.0, half 5.0>, <4 x half> <half 2.0, half 3.0, half 1.0, half 5.0>, <4 x half> <half 1.0, half 2.0, half 3.0, half 4.0>)
  %medv4f16.lane = extractelement <4 x half> %medv4f16, i32 3
  %medv4f16.lane.bits = bitcast half %medv4f16.lane to i16
  %out3 = getelementptr i32, ptr addrspace(1) %out, i32 3
  store i16 %medv4f16.lane.bits, ptr addrspace(1) %out3, align 4
  %unorm4x832 = call i32 @air.pack.unorm4x8.v4f32(<4 x float> <float 0.5, float -1.0, float 2.0, float 0x7FF8000000000000>)
  %out4 = getelementptr i32, ptr addrspace(1) %out, i32 4
  store i32 %unorm4x832, ptr addrspace(1) %out4, align 4
  %unorm4x832.u = call <4 x float> @air.unpack.unorm4x8.v4f32(i32 16711808)
  %unorm4x832.l0 = extractelement <4 x float> %unorm4x832.u, i32 0
  %unorm4x832.i0 = bitcast float %unorm4x832.l0 to i32
  %out5 = getelementptr i32, ptr addrspace(1) %out, i32 5
  store i32 %unorm4x832.i0, ptr addrspace(1) %out5, align 4
  %unorm4x832.l3 = extractelement <4 x float> %unorm4x832.u, i32 3
  %unorm4x832.i3 = bitcast float %unorm4x832.l3 to i32
  %out6 = getelementptr i32, ptr addrspace(1) %out, i32 6
  store i32 %unorm4x832.i3, ptr addrspace(1) %out6, align 4
  %unorm4x816 = call i32 @air.pack.unorm4x8.v4f16(<4 x half> <half 0.5, half -1.0, half 2.0, half 0xH7E00>)
  %out7 = getelementptr i32, ptr addrspace(1) %out, i32 7
  store i32 %unorm4x816, ptr addrspace(1) %out7, align 4
  %unorm4x816.u = call <4 x half> @air.unpack.unorm4x8.v4f16(i32 16711808)
  %unorm4x816.l0 = extractelement <4 x half> %unorm4x816.u, i32 0
  %unorm4x816.i0 = bitcast half %unorm4x816.l0 to i16
  %out8 = getelementptr i32, ptr addrspace(1) %out, i32 8
  store i16 %unorm4x816.i0, ptr addrspace(1) %out8, align 4
  %unorm4x816.l3 = extractelement <4 x half> %unorm4x816.u, i32 3
  %unorm4x816.i3 = bitcast half %unorm4x816.l3 to i16
  %out9 = getelementptr i32, ptr addrspace(1) %out, i32 9
  store i16 %unorm4x816.i3, ptr addrspace(1) %out9, align 4
  %snorm4x832 = call i32 @air.pack.snorm4x8.v4f32(<4 x float> <float -0.5, float -2.0, float 2.0, float 0x7FF8000000000000>)
  %out10 = getelementptr i32, ptr addrspace(1) %out, i32 10
  store i32 %snorm4x832, ptr addrspace(1) %out10, align 4
  %snorm4x832.u = call <4 x float> @air.unpack.snorm4x8.v4f32(i32 8356288)
  %snorm4x832.l0 = extractelement <4 x float> %snorm4x832.u, i32 0
  %snorm4x832.i0 = bitcast float %snorm4x832.l0 to i32
  %out11 = getelementptr i32, ptr addrspace(1) %out, i32 11
  store i32 %snorm4x832.i0, ptr addrspace(1) %out11, align 4
  %snorm4x832.l3 = extractelement <4 x float> %snorm4x832.u, i32 3
  %snorm4x832.i3 = bitcast float %snorm4x832.l3 to i32
  %out12 = getelementptr i32, ptr addrspace(1) %out, i32 12
  store i32 %snorm4x832.i3, ptr addrspace(1) %out12, align 4
  %snorm4x816 = call i32 @air.pack.snorm4x8.v4f16(<4 x half> <half -0.5, half -2.0, half 2.0, half 0xH7E00>)
  %out13 = getelementptr i32, ptr addrspace(1) %out, i32 13
  store i32 %snorm4x816, ptr addrspace(1) %out13, align 4
  %snorm4x816.u = call <4 x half> @air.unpack.snorm4x8.v4f16(i32 8356288)
  %snorm4x816.l0 = extractelement <4 x half> %snorm4x816.u, i32 0
  %snorm4x816.i0 = bitcast half %snorm4x816.l0 to i16
  %out14 = getelementptr i32, ptr addrspace(1) %out, i32 14
  store i16 %snorm4x816.i0, ptr addrspace(1) %out14, align 4
  %snorm4x816.l3 = extractelement <4 x half> %snorm4x816.u, i32 3
  %snorm4x816.i3 = bitcast half %snorm4x816.l3 to i16
  %out15 = getelementptr i32, ptr addrspace(1) %out, i32 15
  store i16 %snorm4x816.i3, ptr addrspace(1) %out15, align 4
  %unorm2x1632 = call i32 @air.pack.unorm2x16.v2f32(<2 x float> <float 0.5, float 2.0>)
  %out16 = getelementptr i32, ptr addrspace(1) %out, i32 16
  store i32 %unorm2x1632, ptr addrspace(1) %out16, align 4
  %unorm2x1632.u = call <2 x float> @air.unpack.unorm2x16.v2f32(i32 4294934528)
  %unorm2x1632.l0 = extractelement <2 x float> %unorm2x1632.u, i32 0
  %unorm2x1632.i0 = bitcast float %unorm2x1632.l0 to i32
  %out17 = getelementptr i32, ptr addrspace(1) %out, i32 17
  store i32 %unorm2x1632.i0, ptr addrspace(1) %out17, align 4
  %unorm2x1632.l1 = extractelement <2 x float> %unorm2x1632.u, i32 1
  %unorm2x1632.i1 = bitcast float %unorm2x1632.l1 to i32
  %out18 = getelementptr i32, ptr addrspace(1) %out, i32 18
  store i32 %unorm2x1632.i1, ptr addrspace(1) %out18, align 4
  %unorm2x1616 = call i32 @air.pack.unorm2x16.v2f16(<2 x half> <half 0.5, half 2.0>)
  %out19 = getelementptr i32, ptr addrspace(1) %out, i32 19
  store i32 %unorm2x1616, ptr addrspace(1) %out19, align 4
  %unorm2x1616.u = call <2 x half> @air.unpack.unorm2x16.v2f16(i32 4294934528)
  %unorm2x1616.l0 = extractelement <2 x half> %unorm2x1616.u, i32 0
  %unorm2x1616.i0 = bitcast half %unorm2x1616.l0 to i16
  %out20 = getelementptr i32, ptr addrspace(1) %out, i32 20
  store i16 %unorm2x1616.i0, ptr addrspace(1) %out20, align 4
  %unorm2x1616.l1 = extractelement <2 x half> %unorm2x1616.u, i32 1
  %unorm2x1616.i1 = bitcast half %unorm2x1616.l1 to i16
  %out21 = getelementptr i32, ptr addrspace(1) %out, i32 21
  store i16 %unorm2x1616.i1, ptr addrspace(1) %out21, align 4
  %unorm2x16_v4f32 = call i32 @air.pack.unorm2x16.v4f32(<4 x float> <float 0.5, float 2.0, float 9.0, float 9.0>)
  %out22 = getelementptr i32, ptr addrspace(1) %out, i32 22
  store i32 %unorm2x16_v4f32, ptr addrspace(1) %out22, align 4
  %unorm2x16_v4f16 = call i32 @air.pack.unorm2x16.v4f16(<4 x half> <half 0.5, half 2.0, half 9.0, half 9.0>)
  %out23 = getelementptr i32, ptr addrspace(1) %out, i32 23
  store i32 %unorm2x16_v4f16, ptr addrspace(1) %out23, align 4
  %snorm2x1632 = call i32 @air.pack.snorm2x16.v2f32(<2 x float> <float -0.5, float 0x7FF8000000000000>)
  %out24 = getelementptr i32, ptr addrspace(1) %out, i32 24
  store i32 %snorm2x1632, ptr addrspace(1) %out24, align 4
  %snorm2x1632.u = call <2 x float> @air.unpack.snorm2x16.v2f32(i32 49152)
  %snorm2x1632.l0 = extractelement <2 x float> %snorm2x1632.u, i32 0
  %snorm2x1632.i0 = bitcast float %snorm2x1632.l0 to i32
  %out25 = getelementptr i32, ptr addrspace(1) %out, i32 25
  store i32 %snorm2x1632.i0, ptr addrspace(1) %out25, align 4
  %snorm2x1632.l1 = extractelement <2 x float> %snorm2x1632.u, i32 1
  %snorm2x1632.i1 = bitcast float %snorm2x1632.l1 to i32
  %out26 = getelementptr i32, ptr addrspace(1) %out, i32 26
  store i32 %snorm2x1632.i1, ptr addrspace(1) %out26, align 4
  %snorm2x1616 = call i32 @air.pack.snorm2x16.v2f16(<2 x half> <half -0.5, half 0xH7E00>)
  %out27 = getelementptr i32, ptr addrspace(1) %out, i32 27
  store i32 %snorm2x1616, ptr addrspace(1) %out27, align 4
  %snorm2x1616.u = call <2 x half> @air.unpack.snorm2x16.v2f16(i32 49152)
  %snorm2x1616.l0 = extractelement <2 x half> %snorm2x1616.u, i32 0
  %snorm2x1616.i0 = bitcast half %snorm2x1616.l0 to i16
  %out28 = getelementptr i32, ptr addrspace(1) %out, i32 28
  store i16 %snorm2x1616.i0, ptr addrspace(1) %out28, align 4
  %snorm2x1616.l1 = extractelement <2 x half> %snorm2x1616.u, i32 1
  %snorm2x1616.i1 = bitcast half %snorm2x1616.l1 to i16
  %out29 = getelementptr i32, ptr addrspace(1) %out, i32 29
  store i16 %snorm2x1616.i1, ptr addrspace(1) %out29, align 4
  %snorm2x16_v4f32 = call i32 @air.pack.snorm2x16.v4f32(<4 x float> <float -0.5, float 0x7FF8000000000000, float 9.0, float 9.0>)
  %out30 = getelementptr i32, ptr addrspace(1) %out, i32 30
  store i32 %snorm2x16_v4f32, ptr addrspace(1) %out30, align 4
  %snorm2x16_v4f16 = call i32 @air.pack.snorm2x16.v4f16(<4 x half> <half -0.5, half 0xH7E00, half 9.0, half 9.0>)
  %out31 = getelementptr i32, ptr addrspace(1) %out, i32 31
  store i32 %snorm2x16_v4f16, ptr addrspace(1) %out31, align 4
  %unorm_rgb10a232 = call i32 @air.pack.unorm.rgb10a2.v4f32(<4 x float> <float 1.0, float 0.5, float -1.0, float 0.5>)
  %out32 = getelementptr i32, ptr addrspace(1) %out, i32 32
  store i32 %unorm_rgb10a232, ptr addrspace(1) %out32, align 4
  %unorm_rgb10a232.u = call <4 x float> @air.unpack.unorm.rgb10a2.v4f32(i32 2148008959)
  %unorm_rgb10a232.l0 = extractelement <4 x float> %unorm_rgb10a232.u, i32 0
  %unorm_rgb10a232.i0 = bitcast float %unorm_rgb10a232.l0 to i32
  %out33 = getelementptr i32, ptr addrspace(1) %out, i32 33
  store i32 %unorm_rgb10a232.i0, ptr addrspace(1) %out33, align 4
  %unorm_rgb10a232.l3 = extractelement <4 x float> %unorm_rgb10a232.u, i32 3
  %unorm_rgb10a232.i3 = bitcast float %unorm_rgb10a232.l3 to i32
  %out34 = getelementptr i32, ptr addrspace(1) %out, i32 34
  store i32 %unorm_rgb10a232.i3, ptr addrspace(1) %out34, align 4
  %unorm_rgb10a216 = call i32 @air.pack.unorm.rgb10a2.v4f16(<4 x half> <half 1.0, half 0.5, half -1.0, half 0.5>)
  %out35 = getelementptr i32, ptr addrspace(1) %out, i32 35
  store i32 %unorm_rgb10a216, ptr addrspace(1) %out35, align 4
  %unorm_rgb10a216.u = call <4 x half> @air.unpack.unorm.rgb10a2.v4f16(i32 2148008959)
  %unorm_rgb10a216.l0 = extractelement <4 x half> %unorm_rgb10a216.u, i32 0
  %unorm_rgb10a216.i0 = bitcast half %unorm_rgb10a216.l0 to i16
  %out36 = getelementptr i32, ptr addrspace(1) %out, i32 36
  store i16 %unorm_rgb10a216.i0, ptr addrspace(1) %out36, align 4
  %unorm_rgb10a216.l3 = extractelement <4 x half> %unorm_rgb10a216.u, i32 3
  %unorm_rgb10a216.i3 = bitcast half %unorm_rgb10a216.l3 to i16
  %out37 = getelementptr i32, ptr addrspace(1) %out, i32 37
  store i16 %unorm_rgb10a216.i3, ptr addrspace(1) %out37, align 4
  %snorm_rgb10a232 = call i32 @air.pack.snorm.rgb10a2.v4f32(<4 x float> <float -1.0, float 0.5, float 1.0, float -1.0>)
  %out38 = getelementptr i32, ptr addrspace(1) %out, i32 38
  store i32 %snorm_rgb10a232, ptr addrspace(1) %out38, align 4
  %snorm_rgb10a232.u = call <4 x float> @air.unpack.snorm.rgb10a2.v4f32(i32 3757310465)
  %snorm_rgb10a232.l0 = extractelement <4 x float> %snorm_rgb10a232.u, i32 0
  %snorm_rgb10a232.i0 = bitcast float %snorm_rgb10a232.l0 to i32
  %out39 = getelementptr i32, ptr addrspace(1) %out, i32 39
  store i32 %snorm_rgb10a232.i0, ptr addrspace(1) %out39, align 4
  %snorm_rgb10a232.l3 = extractelement <4 x float> %snorm_rgb10a232.u, i32 3
  %snorm_rgb10a232.i3 = bitcast float %snorm_rgb10a232.l3 to i32
  %out40 = getelementptr i32, ptr addrspace(1) %out, i32 40
  store i32 %snorm_rgb10a232.i3, ptr addrspace(1) %out40, align 4
  %snorm_rgb10a216 = call i32 @air.pack.snorm.rgb10a2.v4f16(<4 x half> <half -1.0, half 0.5, half 1.0, half -1.0>)
  %out41 = getelementptr i32, ptr addrspace(1) %out, i32 41
  store i32 %snorm_rgb10a216, ptr addrspace(1) %out41, align 4
  %snorm_rgb10a216.u = call <4 x half> @air.unpack.snorm.rgb10a2.v4f16(i32 3757310465)
  %snorm_rgb10a216.l0 = extractelement <4 x half> %snorm_rgb10a216.u, i32 0
  %snorm_rgb10a216.i0 = bitcast half %snorm_rgb10a216.l0 to i16
  %out42 = getelementptr i32, ptr addrspace(1) %out, i32 42
  store i16 %snorm_rgb10a216.i0, ptr addrspace(1) %out42, align 4
  %snorm_rgb10a216.l3 = extractelement <4 x half> %snorm_rgb10a216.u, i32 3
  %snorm_rgb10a216.i3 = bitcast half %snorm_rgb10a216.l3 to i16
  %out43 = getelementptr i32, ptr addrspace(1) %out, i32 43
  store i16 %snorm_rgb10a216.i3, ptr addrspace(1) %out43, align 4
  %unorm_rg11b10f32 = call i32 @air.pack.unorm.rg11b10f.v3f32(<3 x float> <float 1.0, float 2.0, float 0.5>)
  %out44 = getelementptr i32, ptr addrspace(1) %out, i32 44
  store i32 %unorm_rg11b10f32, ptr addrspace(1) %out44, align 4
  %unorm_rg11b10f32.u = call <3 x float> @air.unpack.unorm.rg11b10f.v3f32(i32 1881146304)
  %unorm_rg11b10f32.l0 = extractelement <3 x float> %unorm_rg11b10f32.u, i32 0
  %unorm_rg11b10f32.i0 = bitcast float %unorm_rg11b10f32.l0 to i32
  %out45 = getelementptr i32, ptr addrspace(1) %out, i32 45
  store i32 %unorm_rg11b10f32.i0, ptr addrspace(1) %out45, align 4
  %unorm_rg11b10f32.l2 = extractelement <3 x float> %unorm_rg11b10f32.u, i32 2
  %unorm_rg11b10f32.i2 = bitcast float %unorm_rg11b10f32.l2 to i32
  %out46 = getelementptr i32, ptr addrspace(1) %out, i32 46
  store i32 %unorm_rg11b10f32.i2, ptr addrspace(1) %out46, align 4
  %unorm_rg11b10f16 = call i32 @air.pack.unorm.rg11b10f.v3f16(<3 x half> <half 1.0, half 2.0, half 0.5>)
  %out47 = getelementptr i32, ptr addrspace(1) %out, i32 47
  store i32 %unorm_rg11b10f16, ptr addrspace(1) %out47, align 4
  %unorm_rg11b10f16.u = call <3 x half> @air.unpack.unorm.rg11b10f.v3f16(i32 1881146304)
  %unorm_rg11b10f16.l0 = extractelement <3 x half> %unorm_rg11b10f16.u, i32 0
  %unorm_rg11b10f16.i0 = bitcast half %unorm_rg11b10f16.l0 to i16
  %out48 = getelementptr i32, ptr addrspace(1) %out, i32 48
  store i16 %unorm_rg11b10f16.i0, ptr addrspace(1) %out48, align 4
  %unorm_rg11b10f16.l2 = extractelement <3 x half> %unorm_rg11b10f16.u, i32 2
  %unorm_rg11b10f16.i2 = bitcast half %unorm_rg11b10f16.l2 to i16
  %out49 = getelementptr i32, ptr addrspace(1) %out, i32 49
  store i16 %unorm_rg11b10f16.i2, ptr addrspace(1) %out49, align 4
  %unorm_rg11b10f_v4f32 = call i32 @air.pack.unorm.rg11b10f.v4f32(<4 x float> <float 1.0, float 2.0, float 0.5, float 9.0>)
  %out50 = getelementptr i32, ptr addrspace(1) %out, i32 50
  store i32 %unorm_rg11b10f_v4f32, ptr addrspace(1) %out50, align 4
  %unorm_rg11b10f_v4f16 = call i32 @air.pack.unorm.rg11b10f.v4f16(<4 x half> <half 1.0, half 2.0, half 0.5, half 9.0>)
  %out51 = getelementptr i32, ptr addrspace(1) %out, i32 51
  store i32 %unorm_rg11b10f_v4f16, ptr addrspace(1) %out51, align 4
  %unorm_rgb9e532 = call i32 @air.pack.unorm.rgb9e5.v3f32(<3 x float> <float 1.0, float 0.5, float 0.25>)
  %out52 = getelementptr i32, ptr addrspace(1) %out, i32 52
  store i32 %unorm_rgb9e532, ptr addrspace(1) %out52, align 4
  %unorm_rgb9e532.u = call <3 x float> @air.unpack.unorm.rgb9e5.v3f32(i32 2164326656)
  %unorm_rgb9e532.l0 = extractelement <3 x float> %unorm_rgb9e532.u, i32 0
  %unorm_rgb9e532.i0 = bitcast float %unorm_rgb9e532.l0 to i32
  %out53 = getelementptr i32, ptr addrspace(1) %out, i32 53
  store i32 %unorm_rgb9e532.i0, ptr addrspace(1) %out53, align 4
  %unorm_rgb9e532.l2 = extractelement <3 x float> %unorm_rgb9e532.u, i32 2
  %unorm_rgb9e532.i2 = bitcast float %unorm_rgb9e532.l2 to i32
  %out54 = getelementptr i32, ptr addrspace(1) %out, i32 54
  store i32 %unorm_rgb9e532.i2, ptr addrspace(1) %out54, align 4
  %unorm_rgb9e516 = call i32 @air.pack.unorm.rgb9e5.v3f16(<3 x half> <half 1.0, half 0.5, half 0.25>)
  %out55 = getelementptr i32, ptr addrspace(1) %out, i32 55
  store i32 %unorm_rgb9e516, ptr addrspace(1) %out55, align 4
  %unorm_rgb9e516.u = call <3 x half> @air.unpack.unorm.rgb9e5.v3f16(i32 2164326656)
  %unorm_rgb9e516.l0 = extractelement <3 x half> %unorm_rgb9e516.u, i32 0
  %unorm_rgb9e516.i0 = bitcast half %unorm_rgb9e516.l0 to i16
  %out56 = getelementptr i32, ptr addrspace(1) %out, i32 56
  store i16 %unorm_rgb9e516.i0, ptr addrspace(1) %out56, align 4
  %unorm_rgb9e516.l2 = extractelement <3 x half> %unorm_rgb9e516.u, i32 2
  %unorm_rgb9e516.i2 = bitcast half %unorm_rgb9e516.l2 to i16
  %out57 = getelementptr i32, ptr addrspace(1) %out, i32 57
  store i16 %unorm_rgb9e516.i2, ptr addrspace(1) %out57, align 4
  %unorm_rgb9e5_v4f32 = call i32 @air.pack.unorm.rgb9e5.v4f32(<4 x float> <float 1.0, float 0.5, float 0.25, float 9.0>)
  %out58 = getelementptr i32, ptr addrspace(1) %out, i32 58
  store i32 %unorm_rgb9e5_v4f32, ptr addrspace(1) %out58, align 4
  %unorm_rgb9e5_v4f16 = call i32 @air.pack.unorm.rgb9e5.v4f16(<4 x half> <half 1.0, half 0.5, half 0.25, half 9.0>)
  %out59 = getelementptr i32, ptr addrspace(1) %out, i32 59
  store i32 %unorm_rgb9e5_v4f16, ptr addrspace(1) %out59, align 4
  %unorm4x8_srgb32 = call i32 @air.pack.unorm4x8.srgb.v4f32(<4 x float> <float 0.5, float -1.0, float 1.0, float 0.5>)
  %out60 = getelementptr i32, ptr addrspace(1) %out, i32 60
  store i32 %unorm4x8_srgb32, ptr addrspace(1) %out60, align 4
  %unorm4x8_srgb32.u = call <4 x float> @air.unpack.unorm4x8.srgb.v4f32(i32 2164195516)
  %unorm4x8_srgb32.l0 = extractelement <4 x float> %unorm4x8_srgb32.u, i32 0
  %unorm4x8_srgb32.i0 = bitcast float %unorm4x8_srgb32.l0 to i32
  %out61 = getelementptr i32, ptr addrspace(1) %out, i32 61
  store i32 %unorm4x8_srgb32.i0, ptr addrspace(1) %out61, align 4
  %unorm4x8_srgb32.l3 = extractelement <4 x float> %unorm4x8_srgb32.u, i32 3
  %unorm4x8_srgb32.i3 = bitcast float %unorm4x8_srgb32.l3 to i32
  %out62 = getelementptr i32, ptr addrspace(1) %out, i32 62
  store i32 %unorm4x8_srgb32.i3, ptr addrspace(1) %out62, align 4
  %unorm4x8_srgb16 = call i32 @air.pack.unorm4x8.srgb.v4f16(<4 x half> <half 0.5, half -1.0, half 1.0, half 0.5>)
  %out63 = getelementptr i32, ptr addrspace(1) %out, i32 63
  store i32 %unorm4x8_srgb16, ptr addrspace(1) %out63, align 4
  %unorm4x8_srgb16.u = call <4 x half> @air.unpack.unorm4x8.srgb.v4f16(i32 2164195516)
  %unorm4x8_srgb16.l0 = extractelement <4 x half> %unorm4x8_srgb16.u, i32 0
  %unorm4x8_srgb16.i0 = bitcast half %unorm4x8_srgb16.l0 to i16
  %out64 = getelementptr i32, ptr addrspace(1) %out, i32 64
  store i16 %unorm4x8_srgb16.i0, ptr addrspace(1) %out64, align 4
  %unorm4x8_srgb16.l3 = extractelement <4 x half> %unorm4x8_srgb16.u, i32 3
  %unorm4x8_srgb16.i3 = bitcast half %unorm4x8_srgb16.l3 to i16
  %out65 = getelementptr i32, ptr addrspace(1) %out, i32 65
  store i16 %unorm4x8_srgb16.i3, ptr addrspace(1) %out65, align 4
  %ufloat_tie = call i32 @air.pack.unorm.rg11b10f.v3f32(<3 x float> <float 1.0078125, float 0x3EB0000000000000, float 0xFFF0000000000000>)
  %out66 = getelementptr i32, ptr addrspace(1) %out, i32 66
  store i32 %ufloat_tie, ptr addrspace(1) %out66, align 4
  %ufloat_special = call i32 @air.pack.unorm.rg11b10f.v3f32(<3 x float> <float 0x7FF8000000000000, float 0x7FF0000000000000, float 0x3EC0000000000000>)
  %out67 = getelementptr i32, ptr addrspace(1) %out, i32 67
  store i32 %ufloat_special, ptr addrspace(1) %out67, align 4
  %shared_exponent_carry = call i32 @air.pack.unorm.rgb9e5.v3f32(<3 x float> <float 0.9990234375, float 0.001953125, float 0x7FF8000000000000>)
  %out68 = getelementptr i32, ptr addrspace(1) %out, i32 68
  store i32 %shared_exponent_carry, ptr addrspace(1) %out68, align 4
  ret void
}


!air.version = !{!0}
!air.language_version = !{!1}
!air.kernel = !{!2}
!0 = !{i32 2, i32 5, i32 0}
!1 = !{!"Metal", i32 3, i32 0, i32 0}
!2 = !{ptr @numeric, !6, !7}
!6 = !{}
!7 = !{!9}
!9 = !{i32 0, !"air.buffer", !"air.location_index", i32 0, i32 1, !"air.read_write", !"air.address_space", i32 1, !"air.arg_type_size", i32 4, !"air.arg_type_align_size", i32 4, !"air.arg_type_name", !"uint", !"air.arg_name", !"out"}
