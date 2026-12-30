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

; Placing moves no other item. It fails if the group, or one around it, would
; then cover the item behind it.
(define (place grp item hpos vpos)
  (let ((free (gpsm-item-can-place? grp item hpos vpos)))
    (if (not (eq? free (catch 'glame-error
			      (lambda () (gpsm-item-place grp item hpos vpos) #t)
			      (lambda args #f))))
	(error "gpsm-item-can-place? is wrong"))))
(define (place-new grp hpos vpos size)
  (place grp (new-file size) hpos vpos)
  grp)
(define (place-first grp hpos vpos size)
  (place-new (nth-item grp 0) hpos vpos size)
  grp)
(define (place-deep grp hpos vpos size)
  (place-new (nth-item (nth-item grp 0) 0) hpos vpos size)
  grp)
(define (place-second grp hpos vpos size)
  (place-new (nth-item (nth-item grp 1) 1) hpos vpos size)
  grp)
(define (test-refused name tree . params)
  (apply test-gpsm name tree tree params))
(test-refused "Place a short track if the next group is in the way"
	      '((0 0 ((0 0 10))) (0 1 10))
	      place-first 0 1 5)
(test-refused "Place a track if a group further up has no room"
	      '((0 0 ((0 0 ((0 0 10))))) (0 1 10))
	      place-deep 0 1 5)
(test-refused "Place a track to the right if the next clip is in the way"
	      '((0 0 ((0 0 10) (0 1 10))) (10 0 10))
	      place-first 10 0 5)
(test-refused "Place a track if the group would cross a longer one"
	      '((50 0 ((0 0 10))) (0 1 100))
	      place-first 0 2 5)
(test-refused "Place a track if the next group is empty"
	      '((0 0 ((0 0 10))) (0 1 ()))
	      place-first 0 1 5)
(test-refused "Place a track if a group in another row has no room"
	      '((0 0 10) (0 1 ((0 0 10) (0 1 ((0 0 10))))) (0 3 10))
	      place-second 0 1 5)
(test-refused "Place a clip if a group further right has no room"
	      '((0 0 10) (10 0 ((0 0 10) (10 0 ((0 0 10))))) (30 0 10))
	      place-second 10 0 5)
(test-gpsm "Place a track in an empty group that another one covers"
	   '((0 0 ((0 0 10))) (10 0 5) (2 1 ()))
	   '((2 1 ()) (0 0 ((0 0 10) (0 1 10))) (10 0 5))
	   (lambda (grp)
	     (gpsm-vbox-insert (nth-item grp 1) (new-file 10) 0 1)
	     (place-first grp 0 0 8)))
(test-gpsm "Place a track if there is room behind the group"
	   '((0 0 ((0 0 10))) (0 2 10))
	   '((0 0 ((0 0 10) (0 1 5))) (0 2 10))
	   place-first 0 1 5)
(test-gpsm "Place a track beside another above an empty group"
	   '((0 0 ((0 0 10))) (0 1 ()))
	   '((0 0 ((0 0 10) (10 0 5))) (0 1 ()))
	   place-first 10 0 5)
(test-gpsm "Place a track in a group behind an empty one"
	   '((0 0 ((0 0 10))))
	   '((0 0 ()) (0 0 ((0 0 10) (0 1 5))))
	   (lambda (grp)
	     (gpsm-vbox-insert grp (gpsm-newgrp "empty") 0 0)
	     (place-new (nth-item grp 1) 0 1 5)
	     grp))
(test-gpsm "Place an empty group if the next one is in the way"
	   '((0 0 ((0 0 10))) (0 1 10))
	   '((0 0 ((0 0 10) (0 1 ()))) (0 1 10))
	   (lambda (grp)
	     (place (nth-item grp 0) (gpsm-newgrp "empty") 0 1)
	     grp))
(test-gpsm "Place the item behind a group into it"
	   '((0 0 ((0 0 10))) (0 1 5))
	   '((0 0 ((0 0 10) (0 1 5))))
	   (lambda (grp)
	     (place (nth-item grp 0) (nth-item grp 1) 0 1)
	     grp))
(test-gpsm "Place an empty group in one that shares its position"
	   '((0 0 10))
	   '((0 0 ((5 0 ()))) (0 0 10))
	   (lambda (grp)
	     (gpsm-vbox-insert grp (gpsm-newgrp "empty") 0 0)
	     (place (nth-item grp 0) (gpsm-newgrp "inner") 5 0)
	     grp))

; The item leaves its old position, so the groups around that get smaller.
(test-gpsm "Move a clip inside a group that gets shorter"
	   '((0 1 ((16 1 6))) (18 3 8))
	   '((0 1 ((6 2 6))) (18 3 8))
	   (lambda (grp)
	     (let ((inner (nth-item grp 0)))
	       (place inner (nth-item inner 0) 6 2)
	       grp)))
(test-gpsm "Move a clip out of a group inside one that gets shorter"
	   '((0 1 ((0 0 4) (16 1 ((0 0 6))))) (18 3 8))
	   '((0 1 ((0 0 4) (16 1 ()) (6 2 6))) (18 3 8))
	   (lambda (grp)
	     (let ((inner (nth-item grp 0)))
	       (place inner (nth-item (nth-item inner 1) 0) 6 2)
	       grp)))
(test-gpsm "Move a track out of a group to right below it"
	   '((0 0 ((0 0 10) (0 1 5))))
	   '((0 0 ((0 0 10))) (0 1 5))
	   (lambda (grp)
	     (place grp (nth-item (nth-item grp 0) 1) 0 1)
	     grp))

; Placing keeps a vbox, or else a hbox.
(test-gpsm "Place a track below one that starts later"
	   '((50 0 10))
	   '((50 0 10) (0 1 10))
	   place-new 0 1 10)
(test-gpsm "Place a track above one that starts earlier"
	   '((0 1 100))
	   '((50 0 100) (0 1 100))
	   place-new 50 0 100)
(test-gpsm "Place a clip in front of another"
	   '((50 0 10))
	   '((0 0 10) (50 0 10))
	   place-new 0 0 10)
(test-gpsm "Place a clip behind another"
	   '((0 0 10))
	   '((0 0 10) (50 0 10))
	   place-new 50 0 10)
(test-gpsm "Place a track where an empty group is"
	   '((0 0 10) (0 1 10))
	   '((0 0 10) (0 1 10) (0 2 ()) (20 2 10))
	   (lambda (grp)
	     (gpsm-item-place grp (gpsm-newgrp "empty") 0 2)
	     (place-new grp 20 2 10)))
(test-gpsm "Place an empty clip behind another"
	   '((0 0 10))
	   '((0 0 10) (50 0 0))
	   place-new 50 0 0)
(test-gpsm "Place an empty group beside a track, but above a longer one"
	   '((5 3 3) (8 5 7))
	   '((10 3 ()) (5 3 3) (8 5 7))
	   (lambda (grp)
	     (place grp (gpsm-newgrp "empty") 10 3)
	     grp))
(test-gpsm "Place a clip where an empty group is in a sequence"
	   '((0 0 10) (10 0 ()))
	   '((0 0 10) (10 0 ()) (10 1 5))
	   place-new 10 1 5)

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
