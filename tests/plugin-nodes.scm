; Deleting parts of a network that is a plugin. The plugin needs them.

(use-modules (srfi srfi-1))

(define (add net plugin name)
  (filter-add-node net (filter-new (plugin-get plugin)) name))

(define (works? plugin)
  (catch 'glame-error
	 (lambda () (net-run (filter-new plugin)) #t)
	 (lambda args #f)))

; Makes a plugin of source to middle to mix to drop, with source and middle
; depth networks deep. Calls proc with the network, source, middle and mix.
; Returns if the plugin is still the same and runs.
(define (plugin-after depth name proc)
  (let* ((net (filter-new))
	 (source (add net "sine" "source"))
	 (middle (add net "volume-adjust" "middle"))
	 (mix (add net "mix" "mix"))
	 (drop (add net "drop" "drop")))
    (nodes-connect (list source middle mix drop))
    (let loop ((nodes (list source middle)) (i 0))
      (if (< i depth)
	  (loop (list (filter-collapse "sub" nodes)) (+ i 1))))
    (let* ((plugin (glame_create_plugin net name))
	   (before (filter->string net)))
      (proc net source middle mix)
      (list (string=? before (filter->string net)) (works? plugin)))))

(for-each
  (lambda (depth)
    (let ((name (string-append "depth" (number->string depth))))
      (swtest (string-append "Delete a node with a pipe to a plugin, " name)
	      (lambda ()
		(plugin-after depth (string-append "outer-" name)
		  (lambda (net source middle mix) (filter-delete middle))))
	      '(#t #t))
      (swtest (string-append "Delete a node inside of a plugin, " name)
	      (lambda ()
		(plugin-after depth (string-append "inner-" name)
		  (lambda (net source middle mix) (filter-delete source))))
	      '(#t #t))))
  '(0 1 2))

; Plugins only use the first 31 bytes.
(define long-name (make-string 100 #\x))
(swtest "Use a long name for a plugin"
	(lambda ()
	  (let ((net (filter-new)))
	    (add net "sine" "source")
	    (glame_create_plugin net long-name))
	  (plugin-name (plugin-get long-name)))
	(make-string 31 #\x))

; Nodes added to the plugin later are not marked as parts of it.
; Returns if the plugin runs, and the number of pipes mix has.
(define (delete-later name proc)
  (let* ((pipes #f)
	 (result (plugin-after 1 name
		   (lambda (net source middle mix)
		     (let ((late (add net "sine" "late")))
		       (filter-connect late "out" mix "in")
		       (proc late)
		       (set! pipes (length (append-map port-pipes
						       (filter-ports mix)))))))))
    (list (cadr result) pipes)))
(swtest "Delete a node added to a plugin later"
	(lambda () (delete-later "late-node" filter-delete)) '(#t 3))
(swtest "Delete a port of a node added to a plugin later"
	(lambda ()
	  (delete-later "late-port"
	    (lambda (late) (for-each port-delete (filter-ports late)))))
	'(#t 3))

(swtest "Delete a network that contains a plugin"
	(lambda ()
	  (plugin-after 1 "contained"
	    (lambda (net source middle mix)
	      (let ((parent (filter-new)))
		(filter-add-node parent net "net")
		(filter-delete parent)))))
	'(#t #t))

; Middle has a pipe to the plugin between two that could be deleted.
(swtest "Keep all pipes of a port if a plugin needs one"
	(lambda ()
	  (let* ((net (filter-new))
		 (needed (add net "drop" "needed"))
		 (plugin (glame_create_plugin net "partial"))
		 (source (add net "sine" "source"))
		 (middle (add net "one2n" "middle"))
		 (outer (lambda (node)
			  (filter-collapse "sub" (list node)))))
	    (filter-connect source "out" middle "in")
	    (for-each (lambda (dest) (filter-connect middle "out" dest "in"))
		      (list (add net "drop" "first") needed
			    (add net "drop" "last")))
	    (for-each port-delete (filter-ports (outer (outer middle))))
	    (map (lambda (port)
		   (list (port-label port) (length (port-pipes port))))
		 (filter-ports middle))))
	'(("out" 3) ("in" 0)))
