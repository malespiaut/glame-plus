(test-gpsm-all)

; A group must not end up below itself.
(define outer (gpsm-newgrp "outer"))
(define middle (gpsm-newgrp "middle"))
(define inner (gpsm-newgrp "inner"))
(gpsm-item-place (gpsm-root) outer 0 0)
(gpsm-item-place outer middle 0 0)
(gpsm-item-place middle inner 0 0)

(define (accepts? can-place?)
  (map (lambda (grp) (can-place? grp outer 0 0))
       (list outer middle inner)))

(swtest "Placing a group into itself"
	(lambda () (accepts? gpsm-item-can-place?)) '(#f #f #f))
(swtest "Inserting a group into itself horizontally"
	(lambda () (accepts? gpsm-hbox-can-insert?)) '(#f #f #f))
(swtest "Inserting a group into itself vertically"
	(lambda () (accepts? gpsm-vbox-can-insert?)) '(#f #f #f))
(swtest "Placing a group further up"
	(lambda () (gpsm-item-can-place? outer inner 0 5)) #t)
