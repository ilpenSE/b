main() {
  extrn printf;
  auto x, y, z;
  x = 11;
  y = 12;
  z = 11;

  printf("x = %d*n", x);
  printf("y = %d*n", y);
  printf("z = %d*n", z);

  printf("*nrelations between x and y*n");
  printf("x == y = %d*n", x == y);
  printf("x != y = %d*n", x != y);
  printf("x <  y = %d*n", x < y);
  printf("x <= y = %d*n", x <= y);
  printf("x >  y = %d*n", x > y);
  printf("x >= y = %d*n", x >= y);

  printf("*nrelations between x and z*n");
  printf("x == z = %d*n", x == z);
  printf("x != z = %d*n", x != z);
  printf("x <  z = %d*n", x < z);
  printf("x <= z = %d*n", x <= z);
  printf("x >  z = %d*n", x > z);
  printf("x >= z = %d*n", x >= z);
}
