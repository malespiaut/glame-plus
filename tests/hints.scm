; Hints that tell the GUI how to edit a parameter.

(use-modules ((srfi srfi-1) #:select (find)))

(define (node-param node label)
  (find (lambda (p) (equal? (param-label p) label))
	(filter-params node)))
; Global, because the garbage collector deletes networks without references.
(define net (net-new))
(define (plugin-param plugin label)
  (node-param (net-add-node net plugin) label))
(define (hints param . keys)
  (map (lambda (key) (get-property param key)) keys))

(swtest "File hint"
	(lambda ()
	  (hints (plugin-param "read_file" "filename") FILTERPARAM_WIDGET))
	'("file"))
(swtest "Choice hints"
	(lambda ()
	  (hints (plugin-param "distortion" "mode")
		 FILTERPARAM_WIDGET FILTERPARAM_CHOICES))
	'("choice" "Half Wave rectifier\nFull Wave rectifier\nSinusoider"))

; The labels of the file types come from the audio file library.
(swtest "Choices made at run time"
	(lambda ()
	  (let ((choices (get-property (plugin-param "write_file" "filetype")
				       FILTERPARAM_CHOICES)))
	    (list (string-prefix? "auto\n" choices)
		  (string-any (char-set #\< #\>) choices))))
	'(#t #f))

; No built-in plugin has a knob. The mixer sets these hints on its networks.
(define knob-hints
  `((,FILTERPARAM_WIDGET . "knob")
    (,FILTERPARAM_MIN . "-80.000")
    (,FILTERPARAM_MAX . "20.000")
    (,FILTERPARAM_STEP . "1.000")
    (,FILTERPARAM_PAGE . "4.000")
    (,FILTERPARAM_FORMAT
     . "(lambda (x) (string-append (number->string x) \" dB\"))")))
(define knob-net (net-new))
(define knob (node-param (net-add-node knob-net "distortion") "pregain"))
(for-each (lambda (h) (set-property! knob (car h) (cdr h))) knob-hints)
(define loaded-net
  (eval (call-with-input-string (filter->string knob-net) read)
	(current-module)))
(swtest "Knob hints in a saved network"
	(lambda ()
	  (apply hints (node-param (car (filter-nodes loaded-net)) "pregain")
		 (map car knob-hints)))
	(map cdr knob-hints))

; Saved by GLAME before the hints replaced the "_xml" property.
(define old-network
(let* ((net (filter-new))
	(distortion (filter-add-node net (filter-new (plugin-get "distortion")) "distortion")))
   ((lambda (pdb)
  (let* ((params (map (lambda (param)
		         (cons (param-label param) param))
		       pdb))
	  (pairs (map (lambda (spec)
		        (let ((p (assoc (car spec) params)))
			     (if p
			       (cons (cdr p) (cdr spec))
			       (throw 'glame-error))))
                     (list (append (list "pregain" 10.000000) (list (cons "_desc" "gain before distortion")))
(append (list "fxgain" 1.000000) (list (cons "_desc" "distortion effect gain")))
(append (list "clip" 0.800000) (list (cons "_desc" "clip range")))
(append (list "asym" 0.000000) (list (cons "_desc" "midpoint for asymmetrical clipping")))
(append (list "mode" 2) (list (cons "_desc" "(0) halfwave/asymmetrical(1) fullwave rectifier(2) sinusoider") (cons "_xml" "<?xml version=\"1.0\" standalone=\"no\"?><!DOCTYPE glade-interface SYSTEM \"http://glade.gnome.org/glade-2.0.dtd\"><glade-interface>    <widget class=\"GtkComboBox\" id=\"widget\">      <property name=\"visible\">True</property>      <property name=\"can_focus\">True</property>      <property name=\"items\" translatable=\"yes\">Half Wave rectifier
Full Wave rectifier
Sinusoider</property>    </widget></glade-interface>")))
        ))))
        (for-each
          (lambda (p)
            (param-set! (car p) (cadr p))
            (for-each
              (lambda (prop)
                (set-property! (car p) (car prop) (cdr prop)))
              (cddr p)))
          pairs)))
 (filter-params distortion))
   net))
(swtest "Network with an _xml property"
	(lambda ()
	  (let ((mode (node-param (car (filter-nodes old-network)) "mode")))
	    (cons (param-value mode)
		  (hints mode FILTERPARAM_WIDGET FILTERPARAM_CHOICES))))
	'(2 "choice" "Half Wave rectifier\nFull Wave rectifier\nSinusoider"))

; A parameter of a network gets the hints of the parameter that it sets.
(define (reload network)
  (eval (call-with-input-string (filter->string network) read)
	(current-module)))
(define (all-hints network label)
  (map (lambda (key)
	 (catch 'glame-error
	   (lambda () (get-property (node-param network label) key))
	   (lambda args #f)))
       (cons* FILTERPARAM_CHOICES "_showlabel" (map car knob-hints))))
(define inner-net (net-new))
(define inner-node (net-add-node inner-net "distortion"))
(for-each (lambda (h) (set-property! (node-param inner-node "pregain")
				     (car h) (cdr h)))
	  knob-hints)
(filternetwork-add-param inner-net inner-node "mode" "shape" "a choice")
(filternetwork-add-param inner-net inner-node "pregain" "gain" "a knob")
(define choice-hints
  '("Half Wave rectifier\nFull Wave rectifier\nSinusoider" #f
    "choice" #f #f #f #f #f))
(define gain-hints (cons* #f #f (map cdr knob-hints)))
(define (inner-hints network)
  (list (all-hints network "shape") (all-hints network "gain")))
(swtest "Hints of redirected parameters"
	(lambda () (inner-hints inner-net))
	(list choice-hints gain-hints))
(define loaded-inner (reload inner-net))
(swtest "Hints of redirected parameters in a saved network"
	(lambda () (inner-hints loaded-inner))
	(list choice-hints gain-hints))

; A network in a network, with the parameter redirected twice.
(define outer-net (net-new))
(filter-add-node outer-net inner-net "inner")
(filternetwork-add-param outer-net inner-net "shape" "outer shape" "twice")
(define loaded-outer (reload outer-net))
(swtest "Hints of a parameter redirected twice"
	(lambda ()
	  (param-set! (node-param loaded-outer "outer shape") 2)
	  (list (all-hints outer-net "outer shape")
		(all-hints loaded-outer "outer shape")
		(param-value (node-param (car (filter-nodes loaded-outer))
					 "shape"))))
	(list choice-hints choice-hints 2))

; The title of the parameter would hide another name of the network.
(define title-net (net-new))
(define title-node (net-add-node title-net "volume-adjust"))
(filternetwork-add-param title-net title-node "factor" "factor" "same name")
(filternetwork-add-param title-net title-node "dbgain" "level" "new name")
(define (titles network)
  (map (lambda (label) (cadr (all-hints network label))) '("factor" "level")))
(swtest "Titles of redirected parameters"
	(lambda () (titles title-net))
	'("Gain" #f))

; Hints of the network itself.
(set-property! (node-param title-net "level") "_showlabel" "Level")
(set-property! (node-param title-net "level") FILTERPARAM_MAX "6")
(define loaded-titles (reload title-net))
(swtest "Own hints of a network in a saved network"
	(lambda ()
	  (cons (get-property (node-param loaded-titles "level")
			      FILTERPARAM_MAX)
		(titles loaded-titles)))
	'("6" "Gain" "Level"))

; The network and the node share the samples of a curve.
(define curve-net (net-new))
(define curve-node (net-add-node curve-net "wave"))
(define curve "\"00112233\"")
(param-set! (node-param curve-node "wave") curve)
(filternetwork-add-param curve-net curve-node "wave" "shape" "a curve")
(swtest "A redirected curve"
	(lambda ()
	  (param-delete (node-param curve-net "shape"))
	  (param->string (node-param curve-node "wave")))
	curve)

(swtest "Redirecting a parameter that does not exist"
	(lambda ()
	  (catch 'glame-error
	    (lambda ()
	      (filternetwork-add-param curve-net curve-node "none" "none" ""))
	    (lambda args 'error)))
	'error)

; A parameter still leads to a new one with the old name, but another type.
(define type-inner (net-new))
(define type-node (net-add-node type-inner "pipe-in"))
(filternetwork-add-param type-inner type-node "rate" "value" "a number")
(define type-outer (net-new))
(filter-add-node type-outer type-inner "inner")
(filternetwork-add-param type-outer type-inner "value" "number" "a number")
(param-delete (node-param type-inner "value"))
(param-set! (node-param type-node "cmd") "text")
(filternetwork-add-param type-inner type-node "cmd" "value" "a text")
(swtest "A redirected parameter of another type"
	(lambda ()
	  (catch 'glame-error
	    (lambda () (param-set! (node-param type-outer "number") 22050))
	    (lambda args #f))
	  (param->string (node-param type-inner "value")))
	"\"text\"")
