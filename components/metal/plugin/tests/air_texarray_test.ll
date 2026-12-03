target datalayout = "e-p:64:64:64-i1:8:8-i8:8:8-i16:16:16-i32:32:32-i64:64:64-f32:32:32-f64:64:64-v16:16:16-v24:32:32-v32:32:32-v48:64:64-v64:64:64-v96:128:128-v128:128:128-v192:256:256-v256:256:256-v512:512:512-v1024:1024:1024-n8:16:32"
target triple = "air64-apple-ios16.5.0"

%"struct.metal::texture2d" = type { ptr addrspace(1) }
%"struct.metal::array" = type { [4 x %"struct.metal::texture2d"] }

declare ptr addrspace(2) @air.get_read_sampler()
declare { <4 x half>, i8 } @air.read_texture_2d.i16.v4f16(ptr addrspace(1), ptr addrspace(2), <2 x i16>, <2 x i16>, i16, i32)
declare void @air.write_texture_2d.i16.v4f32(ptr addrspace(1), <2 x i16>, <4 x float>, i16, i32)

define void @texarray(ptr %texs, ptr %outs, ptr addrspace(2) %which, ptr addrspace(1) %out, i32 %gid) {
entry:
  %i = load i32, ptr addrspace(2) %which, align 4
  %z = zext i32 %i to i64
  %p = getelementptr inbounds %"struct.metal::array", ptr %texs, i64 0, i32 0, i64 %z, i32 0
  %tex = load ptr addrspace(1), ptr %p, align 8
  %sampler = call ptr addrspace(2) @air.get_read_sampler()
  %sample = call { <4 x half>, i8 } @air.read_texture_2d.i16.v4f16(ptr addrspace(1) %tex, ptr addrspace(2) %sampler, <2 x i16> zeroinitializer, <2 x i16> zeroinitializer, i16 0, i32 1)
  %color = extractvalue { <4 x half>, i8 } %sample, 0
  %wide = fpext <4 x half> %color to <4 x float>
  %q = getelementptr inbounds [2 x ptr addrspace(1)], ptr %outs, i64 0, i64 1
  %img = load ptr addrspace(1), ptr %q, align 8
  call void @air.write_texture_2d.i16.v4f32(ptr addrspace(1) %img, <2 x i16> zeroinitializer, <4 x float> %wide, i16 0, i32 2)
  store <4 x float> %wide, ptr addrspace(1) %out, align 16
  ret void
}

!air.version = !{!0}
!air.language_version = !{!1}
!air.kernel = !{!2}
!0 = !{i32 2, i32 5, i32 0}
!1 = !{!"Metal", i32 3, i32 0, i32 0}
!2 = !{ptr @texarray, !3, !4}
!3 = !{}
!4 = !{!5, !6, !7, !8, !9}
!5 = !{i32 0, !"air.texture", !"air.location_index", i32 0, i32 4, !"air.read", !"air.arg_type_name", !"array<texture2d<half, read>, 4>", !"air.arg_name", !"texs"}
!6 = !{i32 1, !"air.texture", !"air.location_index", i32 4, i32 2, !"air.write", !"air.arg_type_name", !"array<texture2d<float, write>, 2>", !"air.arg_name", !"outs"}
!7 = !{i32 2, !"air.buffer", !"air.buffer_size", i32 4, !"air.location_index", i32 1, i32 1, !"air.read", !"air.address_space", i32 2, !"air.arg_type_size", i32 4, !"air.arg_type_align_size", i32 4, !"air.arg_type_name", !"uint", !"air.arg_name", !"which"}
!8 = !{i32 3, !"air.buffer", !"air.location_index", i32 0, i32 1, !"air.read_write", !"air.address_space", i32 1, !"air.arg_type_size", i32 16, !"air.arg_type_align_size", i32 16, !"air.arg_type_name", !"float4", !"air.arg_name", !"out"}
!9 = !{i32 4, !"air.thread_position_in_grid", !"air.arg_type_name", !"uint", !"air.arg_name", !"gid"}
