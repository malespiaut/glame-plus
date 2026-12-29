; Networks that finish early or fail to start.

; Swapfile filters without a file name: both fail before the network starts.
(define (failing-net)
  (let ((net (net-new)))
    (nodes-connect (list (net-add-node net "swapfile-in")
			 (net-add-node net "swapfile-out")))
    net))

; Starting such a network could deadlock, on one processor nearly always.
(swtest "Networks that fail to start"
	(lambda ()
	  (for-each (lambda (i)
		      (catch 'glame-error
			     (lambda () (net-run (failing-net)))
			     (lambda args #f)))
		    (iota 1000))
	  'done)
	'done)

(define track (gpsm-newswfile "empty"))
(swtest "Waiting for a finished network"
	(lambda ()
	  (let ((net (net-new)))
	    (nodes-connect
	     (list (net-add-node net "swapfile-in"
				 (list "filename" (gpsm-swfile-filename track)))
		   (net-add-node net "swapfile-out"
				 '("filename" 999) '("flags" 3))))
	    (let ((context (filter-launch net)))
	      (filter-start context)
	      (usleep 200000)
	      (catch 'glame-error
		     (lambda () (filter-wait context) 'finished)
		     (lambda args 'error)))))
	'finished)

(swtest "Reason why a network fails"
	(lambda ()
	  (let ((out (open-output-string)))
	    (with-error-to-port out
	      (lambda ()
		(catch 'glame-error
		       (lambda () (net-run (failing-net)))
		       (lambda args #f))))
	    (->bool (string-contains (get-output-string out)
				     "swapfile-in: no input filename"))))
	#t)
