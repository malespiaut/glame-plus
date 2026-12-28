; A filter handle used after filter-delete.

(define node (filter-new (plugin-get "null")))
(filter-delete node)

(define (use-stale proc)
  (lambda ()
    (catch 'glame-error
	   (lambda () (proc node))
	   (lambda args 'error))))

(swtest "Name of a deleted filter" (use-stale filter-name) 'error)
(swtest "Parameters of a deleted filter" (use-stale filter-params) 'error)
(swtest "Second delete" (use-stale filter-delete) 'error)
(gc)
(swtest "Printing a deleted filter"
	(lambda () (object->string node)) "#<deleted filter>")
