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

; Runs until it is stopped.
(define (endless-net . sink)
  (let ((net (net-new)))
    (nodes-connect
     (list (net-add-node net "swapfile-in"
			 (list "filename" (gpsm-swfile-filename track))
			 '("size" 1000) '("flags" 1))
	   (apply net-add-node net sink)))
    net))

; With size 0, swapfile-out ends at once and closes its end of the pipe. If the
; program had it too, the source would block once the pipe is full. The program
; ends when cglame has ended.
(swtest "Stopping a network while a program runs"
	(lambda ()
	  (let ((context (filter-launch
			  (endless-net "swapfile-out" '("filename" 999)
				       '("flags" 3) '("size" 0)))))
	    (system "while kill -0 $PPID; do sleep 0.1; done 2>/dev/null &")
	    (filter-start context)
	    ; Time to fill the pipe.
	    (usleep 200000)
	    (filter-terminate context)
	    'stopped))
	'stopped)

; Stopping a network, also with Ctrl-C, is not an error.
(define (stop-net stop)
  (let ((context (filter-launch (endless-net "drop"))))
    (filter-start context)
    (stop context)
    (catch 'glame-error
	   (lambda () (filter-wait context) (filter-wait context) 'stopped)
	   (lambda args 'error))))
; Ignored outside of filter-wait. The shell stops when cglame has ended.
(sigaction SIGINT SIG_IGN)
(swtest "Stopping a running network"
	(lambda ()
	  (system "while kill -INT $PPID; do sleep 0.1; done 2>/dev/null &")
	  (list (stop-net filter-terminate) (stop-net identity)))
	'(stopped stopped))
