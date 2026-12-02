target datalayout = "e-p:64:64:64-i32:32-i64:64-v96:128:128-n8:16:32"
target triple = "air64-apple-ios16.5.0"

declare ptr addrspace(1) @air.get_null_texture_2d()
declare ptr addrspace(2) @air.get_read_sampler()
declare { <4 x half>, i8 } @air.read_texture_2d.i16.v4f16(ptr addrspace(1), ptr addrspace(2), <2 x i16>, <2 x i16>, i16, i32)

define void @texture_phi(ptr addrspace(1) %tex0, ptr addrspace(1) %tex1, ptr addrspace(1) %tex2, ptr addrspace(1) %out, i32 %gid) {
entry:
  %null = call ptr addrspace(1) @air.get_null_texture_2d()
  switch i32 %gid, label %fetch [
    i32 0, label %first
    i32 1, label %second
    i32 2, label %third
  ]
first:
  br label %fetch
second:
  br label %fetch
third:
  br label %fetch
fetch:
  %tex = phi ptr addrspace(1) [ %null, %entry ], [ %tex0, %first ], [ %tex1, %second ], [ %tex2, %third ]
  %sampler = call ptr addrspace(2) @air.get_read_sampler()
  %sample = call { <4 x half>, i8 } @air.read_texture_2d.i16.v4f16(ptr addrspace(1) %tex, ptr addrspace(2) %sampler, <2 x i16> zeroinitializer, <2 x i16> zeroinitializer, i16 0, i32 1)
  %color = extractvalue { <4 x half>, i8 } %sample, 0
  store <4 x half> %color, ptr addrspace(1) %out, align 8
  ret void
}

!air.version = !{!0}
!air.language_version = !{!1}
!air.kernel = !{!2}
!0 = !{i32 2, i32 5, i32 0}
!1 = !{!"Metal", i32 3, i32 0, i32 0}
!2 = !{ptr @texture_phi, !3, !4}
!3 = !{}
!4 = !{!5, !6, !7, !8, !9}
!5 = !{i32 0, !"air.texture", !"air.location_index", i32 0, i32 1, !"air.read", !"air.arg_type_name", !"texture2d<half, read>", !"air.arg_name", !"tex0"}
!6 = !{i32 1, !"air.texture", !"air.location_index", i32 1, i32 1, !"air.read", !"air.arg_type_name", !"texture2d<half, read>", !"air.arg_name", !"tex1"}
!7 = !{i32 2, !"air.texture", !"air.location_index", i32 2, i32 1, !"air.read", !"air.arg_type_name", !"texture2d<half, read>", !"air.arg_name", !"tex2"}
!8 = !{i32 3, !"air.buffer", !"air.location_index", i32 0, i32 1, !"air.read_write", !"air.address_space", i32 1, !"air.arg_type_size", i32 8, !"air.arg_type_align_size", i32 8, !"air.arg_type_name", !"half4", !"air.arg_name", !"out"}
!9 = !{i32 4, !"air.thread_position_in_grid", !"air.arg_type_name", !"uint", !"air.arg_name", !"gid"}
