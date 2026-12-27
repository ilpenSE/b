main()
{
  extrn printf;
  auto v 10;
  v[0] = 1;
  v[1] = 5;

  printf("v = %p*n", v);
  printf("v[0] = %d*n", v[0]);
  printf("v[1] = %d*n", v[1]);
  printf("**v = %d*n", *v);

  /*
  This is NOT 5 because pointer arithmetics not work like in C
  This is pure addition and dereferencing: v + 1 increments v pointer by 1 byte
  */
  printf("**v + 1 = %d*n", *(v + 1));
}
