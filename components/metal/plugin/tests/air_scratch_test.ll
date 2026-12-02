target datalayout = "e-p:64:64:64-i32:32-i64:64-v96:128:128-n8:16:32"
target triple = "air64-apple-ios16.5.0"

define void @scratch(ptr addrspace(1) %out, ptr addrspace(1) %other, i32 %gid) {
entry:
  %a = alloca [2 x i32], align 4
  %b = alloca [2 x i32], align 4
  %cond = icmp eq i32 %gid, 0
  br i1 %cond, label %left, label %right
left:
  %pa = getelementptr [2 x i32], ptr %a, i32 0, i32 1
  br label %join
right:
  %pb = getelementptr [2 x i32], ptr %b, i32 0, i32 1
  br label %join
join:
  %p = phi ptr [ %pa, %left ], [ %pb, %right ]
  store i32 42, ptr %p
  %v = load i32, ptr %p
  store i32 %v, ptr addrspace(1) %out
  ret void
}


!air.version = !{!0}
!air.language_version = !{!1}
!air.kernel = !{!2}
!0 = !{i32 2, i32 5, i32 0}
!1 = !{!"Metal", i32 3, i32 0, i32 0}
!2 = !{ptr @scratch, !6, !8}
!6 = !{}
!8 = !{!9, !10, !11}
!9 = !{i32 0, !"air.buffer", !"air.location_index", i32 0, i32 1, !"air.read_write", !"air.address_space", i32 1, !"air.arg_type_size", i32 4, !"air.arg_type_align_size", i32 4, !"air.arg_type_name", !"uint", !"air.arg_name", !"out"}
!10 = !{i32 1, !"air.buffer", !"air.location_index", i32 1, i32 1, !"air.read_write", !"air.address_space", i32 1, !"air.arg_type_size", i32 4, !"air.arg_type_align_size", i32 4, !"air.arg_type_name", !"uint", !"air.arg_name", !"other"}
!11 = !{i32 2, !"air.thread_position_in_grid", !"air.arg_type_name", !"uint", !"air.arg_name", !"gid"}
