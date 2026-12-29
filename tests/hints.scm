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
