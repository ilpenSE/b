main() {
  extrn printf;
  auto x, pX, ppX;
  x = 'a';
  printf("x = %c*n", x);

  /* pX holds address of x */
  pX = &x;
  printf("**pX = %c*n", *pX);

  /* Dereference and assign value to it */
  *pX = 'b';
  printf("**pX = %c*n", *pX);
  printf("x = %c*n", x); /* This should show b too */

  ppX = &pX;
  printf("**ppX = %p*n", *ppX); /* shows pX itself which is x's address */
  printf("&x = %p*n", &x);
  printf("****ppX = %c*n", **ppX); /* shows value of x */

  /* Taking address of dereference folds to itself in terms of optimization */
  pX = &*pX;
  printf("**pX = %c*n", *pX);
}
