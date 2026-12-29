; Hints made from the range hints of a LADSPA plugin.

(use-modules ((srfi srfi-1) #:select (find)))

(define net (net-new))
(define plugin (net-add-node net "ladspa_hints"))
(define (hint label key)
  (let ((param (find (lambda (p) (equal? (param-label p) label))
		     (filter-params plugin))))
    (catch 'glame-error
	   (lambda () (get-property param key))
	   (lambda args #f))))
(define (hints label)
  (map (lambda (key) (hint label key))
       (list FILTERPARAM_WIDGET FILTERPARAM_MIN FILTERPARAM_MAX
	     FILTERPARAM_STEP FILTERPARAM_PAGE)))

(swtest "Slider hints"
	(lambda () (hints "range"))
	'("slider" "-1.5" "20" "0.1" "1"))
; The limits have the precision of a float.
(swtest "Small range"
	(lambda () (hints "small"))
	'("slider" "9.99999975e-05" "0.00499999989" "1e-05" "0.0001"))
(swtest "One limit"
	(lambda () (hints "minimum"))
	'(#f "0.25" "1e+19" "0.01" "0.1"))
(swtest "Integer"
	(lambda () (hints "integer"))
	'(#f "-1000" "8" "1" "1"))
(swtest "Toggle"
	(lambda () (hints "toggle"))
	'(#f "0" "1" "1" "1"))
(swtest "No limits"
	(lambda () (hints "free"))
	'(#f #f #f #f #f))

; Defaults that depend on the samplerate.
(define (node-param node label)
  (find (lambda (p) (equal? (param-label p) label)) (filter-params node)))
(define (node-values node . labels)
  (map (lambda (label) (param-value (node-param node label))) labels))
(define (max-hint node)
  (get-property (node-param node "frequency") FILTERPARAM_MAX))
(define (add-source net rate)
  (net-add-node net "sine" `("rate" ,rate)))
; Global, because the garbage collector deletes networks without references.
(define nets '())
(define (new-net)
  (set! nets (cons (net-new) nets))
  (car nets))
(define (add-connected net rate . params)
  (let ((node (apply net-add-node net "ladspa_hints" params)))
    (filter-connect (add-source net rate) "out" node "in")
    node))
(define (load-net net)
  (set! nets (cons (eval (call-with-input-string (filter->string net) read)
			 (current-module))
		   nets))
  (car nets))

(swtest "Default without input"
	(lambda () (node-values plugin "frequency" "samples"))
	'(22050.0 88200))
(swtest "Default and range fit the input"
	(lambda ()
	  (map (lambda (rate)
		 (let ((node (add-connected (new-net) rate)))
		   (cons (max-hint node) (node-values node "frequency" "samples"))))
	       '(8000 96000)))
	'(("4000" 4000.0 16000) ("48000" 48000.0 192000)))
(swtest "Default follows the input"
	(lambda ()
	  (let* ((net (new-net))
		 (node (net-add-node net "ladspa_hints"))
		 (source (add-source net 8000)))
	    (filter-connect source "out" node "in")
	    (param-set! (node-param source "rate") 32000)
	    (node-values node "frequency" "samples")))
	'(16000.0 64000))
(swtest "Set value stays"
	(lambda ()
	  (node-values (add-connected (new-net) 8000 '("frequency" 1000.0))
		  "frequency" "samples"))
	'(1000.0 16000))
(swtest "Value set to the default stays"
	(lambda ()
	  (node-values (add-connected (new-net) 8000 '("frequency" 22050.0))
		  "frequency"))
	'(22050.0))
(swtest "Default follows the rate parameter"
	(lambda ()
	  (let ((node (net-add-node (new-net) "ladspa_generator"
				    '("frequency" 1000.0)
				    '("GLAME Sample Rate" 8000))))
	    (node-values node "frequency" "samples")))
	'(1000.0 16000))

; A network that exports the frequency, with an input port.
(define (effect-net . params)
  (let* ((net (new-net))
	 (node (apply net-add-node net "ladspa_hints" params)))
    (filternetwork-add-input net node "in" "in" "input")
    (filternetwork-add-param net node "frequency" "cutoff" "cutoff")
    net))
(define (connect-copy effect)
  (let ((net (new-net))
	(copy (filter-new effect)))
    (filter-add-node net copy "effect")
    (filter-connect (add-source net 8000) "out" copy "in")
    copy))
(define (inner-values copy)
  (node-values (car (filter-nodes copy)) "frequency" "samples"))
(swtest "Default in a copied network"
	(lambda () (inner-values (connect-copy (effect-net))))
	'(4000.0 16000))
(swtest "Set value in a copied network"
	(lambda ()
	  (let ((effect (effect-net)))
	    (param-set! (node-param effect "cutoff") 1000.0)
	    (inner-values (connect-copy effect))))
	'(1000.0 16000))

; Saves a network with a node, or with a network around it, and changes the
; samplerate after loading it.
(define (reload-values net get-node)
  (let* ((loaded (load-net net))
	 (source (find (lambda (n) (node-param n "rate"))
		       (filter-nodes loaded)))
	 (node (find (lambda (n) (not (node-param n "rate")))
		     (filter-nodes loaded))))
    (param-set! (node-param source "rate") 32000)
    (node-values (get-node node) "frequency" "samples")))
(swtest "Saved network"
	(lambda ()
	  (let ((net (new-net)))
	    (add-connected net 8000 '("samples" 5))
	    (reload-values net (lambda (node) node))))
	'(16000.0 5))
(swtest "Saved network in a network"
	(lambda ()
	  (connect-copy (effect-net '("samples" 5)))
	  (reload-values (car nets) (lambda (node) (car (filter-nodes node)))))
	'(16000.0 5))

; Hints that somebody has set.
(define range-keys (list FILTERPARAM_WIDGET FILTERPARAM_MIN FILTERPARAM_MAX "my"))
(define (set-range! param)
  (for-each (lambda (key value) (set-property! param key value))
	    range-keys '("knob" "20" "2000" "x")))
(define (get-range param)
  (map (lambda (key) (get-property param key)) range-keys))
(define my-range '("knob" "20" "2000" "x"))
(define (find-node net label)
  (find (lambda (n) (node-param n label)) (filter-nodes net)))
; A connected node with these hints. Returns the network.
(define (ranged-net)
  (let ((net (new-net)))
    (set-range! (node-param (add-connected net 44100) "frequency"))
    net))

(swtest "Set hints stay, others follow the input"
	(lambda ()
	  (let* ((net (new-net))
		 (node (net-add-node net "ladspa_hints"))
		 (param (node-param node "frequency")))
	    (set-range! param)
	    (filter-connect (add-source net 8000) "out" node "in")
	    (list (get-range param) (get-property param FILTERPARAM_PAGE)
		  (param-value param))))
	(list my-range "10" 4000.0))
; At 4000, the computed limit is 2000 too.
(swtest "Set hints stay after several changes"
	(lambda ()
	  (let* ((net (ranged-net))
		 (param (node-param (find-node net "samples") "frequency")))
	    (for-each (lambda (rate)
			(param-set! (node-param (find-node net "rate") "rate") rate))
		      '(4000 96000))
	    (list (get-range param) (param-value param))))
	(list my-range 48000.0))
(swtest "Set hints in a saved network"
	(lambda ()
	  (let ((net (load-net (ranged-net))))
	    (get-range (node-param (find-node net "samples") "frequency"))))
	my-range)
; 22050 is the limit of a new node.
(swtest "Changed limit in a saved network"
	(lambda ()
	  (let* ((net (new-net))
		 (param (node-param (add-connected net 48000) "frequency")))
	    (set-property! param FILTERPARAM_MAX "22050")
	    (param-set! (node-param (find-node net "rate") "rate") 96000)
	    (max-hint (find-node (load-net net) "samples"))))
	"22050")
(swtest "Set hints in a copied network"
	(lambda ()
	  (let ((net (filter-new (ranged-net))))
	    (set! nets (cons net nets))
	    (get-range (node-param (find-node net "samples") "frequency"))))
	my-range)
(swtest "Set hints of an exported default in a saved network"
	(lambda ()
	  (let ((copy (connect-copy (effect-net))))
	    (set-range! (node-param copy "cutoff"))
	    (let ((loaded (find-node (load-net (car nets)) "cutoff")))
	      (list (get-range (node-param loaded "cutoff"))
		    (inner-values loaded)))))
	(list my-range '(4000.0 16000)))

(swtest "Control input does not set the rate"
	(lambda ()
	  (let* ((net (new-net))
		 (node (net-add-node net "ladspa_hints")))
	    (filter-connect (add-source net 8000) "out" node "range")
	    (node-values node "frequency" "samples")))
	'(22050.0 88200))
