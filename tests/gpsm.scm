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

; Must be last: the items above belong to the closed project.
(define (labels group)
  (map gpsm-item-label (gpsm-grp-items group)))
(define before (labels (gpsm-root)))
(define swapfile (string-append (getenv "HOME") "/.glameswap"))
(gpsm-close)
(gpsm-init swapfile 3)
(swtest "Project after gpsm-close and gpsm-init"
	(lambda () (list (pair? (member "outer" before)) (labels (gpsm-root))))
	(list #t before))
(swtest "Undo steps set by gpsm-init"
	(lambda () (gpsm-set-max-saved-ops! -1)) 3)
(gpsm-close)
(gpsm-init swapfile -1)
(swtest "Negative number of undo steps in gpsm-init"
	(lambda () (gpsm-set-max-saved-ops! -1)) 3)
(define track (gpsm-newswfile "track"))
(gpsm-op-prepare track)
(swtest "Undo step after a negative number"
	(lambda () (gpsm-op-can-undo? track)) #t)
