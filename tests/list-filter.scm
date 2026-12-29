; The filter procedure of Guile, which GLAME must not replace.

(swtest "List filter" (lambda () (filter even? '(1 2 3 4))) '(2 4))
