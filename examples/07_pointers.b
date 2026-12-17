/* TODO: Make this use printf() when variadics are supported to call libc functions */
show(x) {
  extrn putchar;
  putchar(x);
  putchar('*n');
}

main() {
  auto x, pX, ppX;
  x = 'a';
  show(x);

  /* pX holds address of x */
  pX = &x;
  show(*pX);

  /* Dereference and assign value to it */
  *pX = 'b';
  show(*pX);
  show(x); /* This should show b too */

  ppX = &pX;
  show(*ppX); /* shows pX itself which is x's address */
  show(**ppX); /* shows value of x */

  /* Taking address of dereference folds to itself in terms of optimization */
  pX = &*pX;
  show(*pX);
}
