main() {
  extrn printf;
  auto x, y, z;
  x = 18;
  y = 12;

  shown('x', x);
  shown('y', y);

  printf("!x    = ");  printn(!x);
  printf("-x    = ");  printn_neg(-x);
  printf("x + y = ");  printn(x + y);
  printf("x - y = ");  printn(x - y);
  printf("x ** y = "); printn(x * y);
  printf("x / y = ");  printn(x / y);
  printf("x % y = ");  printn(x % y);
  printf("x & y = ");  printn(x & y);
  printf("x | y = ");  printn(x | y);
}

/* Prints number `n` up to 5 digits */
printn(n) {
  extrn putchar;
  putchar(n / 10000 % 10 + '0');
  putchar(n / 1000 % 10 + '0');
  putchar(n / 100 % 10 + '0');
  putchar(n / 10 % 10 + '0');
  putchar(n % 10 + '0');
  putchar('*n');
}

printn_neg(n) {
  extrn putchar;
  putchar('-');
  n = -n;
  putchar(n / 10000 % 10 + '0');
  putchar(n / 1000 % 10 + '0');
  putchar(n / 100 % 10 + '0');
  putchar(n / 10 % 10 + '0');
  putchar(n % 10 + '0');
  putchar('*n');
}

shown(name, n) {
  extrn putchar, printf;
  printf("value of ");
  putchar(name);
  printf(" = ");
  printn(n);
}
