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
	'("slider" "-1.500" "20.000" "0.100" "1.000"))
(swtest "One limit"
	(lambda () (hints "minimum"))
	'(#f "0.250" "10000000000000000000.000" "0.010" "0.100"))
(swtest "Integer"
	(lambda () (hints "integer"))
	'(#f "-1000.000" "8.000" "1.000" "1.000"))
(swtest "Toggle"
	(lambda () (hints "toggle"))
	'(#f "0.000" "1.000" "1.000" "1.000"))
(swtest "No limits"
	(lambda () (hints "free"))
	'(#f #f #f #f #f))
