main() {
  extrn printf;
  auto x, y, z;
  x = 18;
  y = 12;

  printf("x = %d*n", x);
  printf("y = %d*n", y);

  printf("*n");

  printf("!x    = %d*n",  !x);
  printf("-x    = %d*n",  -x);
  printf("x + y = %d*n",  x + y);
  printf("x - y = %d*n",  x - y);
  printf("x ** y = %d*n", x * y);
  printf("x / y = %d*n",  x / y);
  printf("x % y = %d*n",  x % y);
  printf("x & y = %d*n",  x & y);
  printf("x | y = %d*n",  x | y);
}
