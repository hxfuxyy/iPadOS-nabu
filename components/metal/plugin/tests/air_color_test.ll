target datalayout = "e-p:64:64:64-i64:64-v96:128:128-n8:16:32"
target triple = "air64-apple-ios16.5.0"

declare i32 @air.pack.unorm4x8.srgb.v4f32(<4 x float>)
declare <4 x float> @air.unpack.unorm4x8.srgb.v4f32(i32)

define void @color(ptr addrspace(1) %pixels, i32 %gid) {
  %at = getelementptr <4 x float>, ptr addrspace(1) %pixels, i32 %gid
  %sample = load <4 x float>, ptr addrspace(1) %at, align 16
  %packed = call i32 @air.pack.unorm4x8.srgb.v4f32(<4 x float> %sample)
  %linear = call <4 x float> @air.unpack.unorm4x8.srgb.v4f32(i32 %packed)
  store <4 x float> %linear, ptr addrspace(1) %at, align 16
  ret void
}

!air.version = !{!0}
!air.language_version = !{!1}
!air.kernel = !{!2}
!0 = !{i32 2, i32 5, i32 0}
!1 = !{!"Metal", i32 3, i32 0, i32 0}
!2 = !{ptr @color, !3, !4}
!3 = !{}
!4 = !{!5, !6}
!5 = !{i32 0, !"air.buffer", !"air.location_index", i32 0, i32 1, !"air.read_write", !"air.address_space", i32 1, !"air.arg_type_size", i32 16, !"air.arg_type_align_size", i32 16, !"air.arg_type_name", !"float4", !"air.arg_name", !"pixels"}
!6 = !{i32 1, !"air.thread_position_in_grid", !"air.arg_type_name", !"uint", !"air.arg_name", !"gid"}
