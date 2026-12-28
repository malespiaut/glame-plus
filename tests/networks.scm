; Networks created and left to the garbage collector.

(define networks 2000)

; Deleting a network invalidates the handles of its nodes. Keep only those, to
; see that the networks really are deleted.
(define nodes
  (map (lambda (i) (net-add-node (net-new) "null")) (iota networks)))

(define (deleted? node)
  (catch 'glame-error
	 (lambda () (filter-name node) #f)
	 (lambda args #t)))

(gc)

; Guile scans the stack conservatively, so a few networks may survive.
(swtest "Garbage-collected networks"
	(lambda ()
	  (let ((deleted (length (delq #f (map deleted? nodes)))))
	    (display deleted)
	    (display " networks deleted\n")
	    (> deleted (* 0.95 networks))))
	#t)
