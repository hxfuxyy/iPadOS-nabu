target datalayout = "e-p:64:64:64-i64:64-v96:128:128-n8:16:32"
target triple = "air64-apple-ios16.5.0"

define void @guarded(ptr addrspace(1) %out, ptr addrspace(1) %other, i32 %gid) {
entry:
  %cond = icmp eq i32 %gid, 0
  br i1 %cond, label %left, label %right
left:
  %a = getelementptr i32, ptr addrspace(1) %out, i32 1
  br label %join
right:
  %b = getelementptr i32, ptr addrspace(1) %other, i32 %gid
  br label %join
join:
  %p = phi ptr addrspace(1) [ %a, %left ], [ %b, %right ]
  %q = getelementptr i32, ptr addrspace(1) %p, i32 1
  store i32 42, ptr addrspace(1) %q
  %v = load i32, ptr addrspace(1) %p
  store i32 %v, ptr addrspace(1) %out
  ret void
}


!air.version = !{!0}
!air.language_version = !{!1}
!air.kernel = !{!2}
!0 = !{i32 2, i32 5, i32 0}
!1 = !{!"Metal", i32 3, i32 0, i32 0}
!2 = !{ptr @guarded, !6, !8}
!6 = !{}
!8 = !{!9, !10, !11}
!9 = !{i32 0, !"air.buffer", !"air.location_index", i32 0, i32 1, !"air.read_write", !"air.address_space", i32 1, !"air.arg_type_size", i32 4, !"air.arg_type_align_size", i32 4, !"air.arg_type_name", !"uint", !"air.arg_name", !"out"}
!10 = !{i32 1, !"air.buffer", !"air.location_index", i32 1, i32 1, !"air.read_write", !"air.address_space", i32 1, !"air.arg_type_size", i32 4, !"air.arg_type_align_size", i32 4, !"air.arg_type_name", !"uint", !"air.arg_name", !"other"}
!11 = !{i32 2, !"air.thread_position_in_grid", !"air.arg_type_name", !"uint", !"air.arg_name", !"gid"}
