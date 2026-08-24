# dpcr-routing-protocol.h

89-91.
    nên tận dụng neighborGoList rút ngắn routing không?


# dpcr-routin-protocol.cc

649.
    không phải chỉ mỗi nmSet rỗng là silent, còn goList và điều kiện GO silent nữa --- isSilent cũng đang bị thừa. Điều kiện forward RREQ ở trong RecvRreq()
261.
    có nên đưa DATA vào pendingQueue trước rồi mới tìm đường?
833.
    hop mới nhỏ hơn hop cũ vẫn forward RREQ
880.
    hopCount là hopCount từ RREQ hay bắt đầu lại từ 0? hopCount này có tác dụng gì?
981-1023.
    đang có vấn đề, cần xem lại.
1252-1271.
    RERR broadcast? có ảnh hưởng tói RecvRerr()?
.....
    Chưa có bộ đệm bóng.
