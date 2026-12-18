main() {
  extrn puts;
  auto x, y, z;
  x = 11;
  y = 12;
  z = 11;

  shown('x', x);
  shown('y', y);
  shown('z', z);

  puts("relations between x and y");
  printn(x == y);
  printn(x != y);
  printn(x < y);
  printn(x <= y);
  printn(x > y);
  printn(x >= y);

  puts("relations between x and z");
  printn(x == z);
  printn(x != z);
  printn(x < z);
  printn(x <= z);
  printn(x > z);
  printn(x >= z);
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

shown(name, n) {
  extrn putchar, printf;
  printf("value of ");
  putchar(name);
  printf(" = ");
  printn(n);
}
