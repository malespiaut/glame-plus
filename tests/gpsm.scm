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

; The items behind a group make room when it grows, and close the gap when it
; shrinks, also if the change is deeper in the tree.
(define (nth-item grp n)
  (list-ref (reverse (gpsm-grp-items grp)) n))
(define (new-file size)
  (car (gpsm-grp-items (test-gpsm-spec-to-tree (list (list 0 0 size))))))
(define (insert-deep insert)
  (lambda (grp hpos vpos size)
    (insert (nth-item (nth-item grp 0) 0) (new-file size) hpos vpos)
    grp))
(define (cut-deep cut)
  (lambda (grp n)
    (cut (nth-item (nth-item (nth-item grp 0) 0) n))
    grp))
(test-gpsm "Insert at the end of a group"
	   '((0 0 ((0 0 ((0 0 10))))) (0 1 ((0 0 10))))
	   '((0 0 ((0 0 ((0 0 10) (0 1 5))))) (0 2 ((0 0 10))))
	   (insert-deep gpsm-vbox-insert) 0 1 5)
(test-gpsm "Insert into an empty group"
	   '((0 0 ((0 0 ()))) (0 1 10))
	   '((0 0 ((0 0 ((0 0 10))))) (0 2 10))
	   (insert-deep gpsm-vbox-insert) 0 0 10)
(test-gpsm "Insert a longer track in a sequence"
	   '((0 0 ((0 0 ((0 0 10))))) (10 0 10))
	   '((0 0 ((0 0 ((0 0 10) (0 1 15))))) (15 0 10))
	   (insert-deep gpsm-vbox-insert) 0 1 15)
(test-gpsm "Cut at the end of a group"
	   '((0 0 ((0 0 ((0 0 10) (0 1 10))))) (0 2 10))
	   '((0 0 ((0 0 ((0 0 10))))) (0 1 10))
	   (cut-deep gpsm-vbox-cut) 1)
(test-gpsm "Cut the only track of a group"
	   '((0 0 ((0 0 ((0 0 10))))) (0 1 10))
	   '((0 0 ((0 0 ()))) (0 0 10))
	   (cut-deep gpsm-hbox-cut) 0)
(test-gpsm "Insert a track where it is"
	   '((0 0 10) (0 1 5))
	   '((0 0 10) (0 1 5))
	   (lambda (grp) (gpsm-vbox-insert grp (nth-item grp 0) 0 0) grp))

; An empty group has no height, so the next item starts at the same position.
(define ordered (test-gpsm-spec-to-tree '((0 0 10) (0 1 10))))
(gpsm-vbox-insert ordered (gpsm-newgrp "empty") 0 1)
(gpsm-item-place (gpsm-root) ordered 0 10)
(define (last-group)
  (car (gpsm-grp-items (gpsm-root))))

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
(swtest "Empty group after gpsm-close and gpsm-init"
	(lambda () (test-gpsm-tree-to-spec (last-group)))
	'((0 0 10) (0 1 ()) (0 1 10)))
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
