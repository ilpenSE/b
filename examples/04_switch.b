main()
{
  extrn puts;
  auto a;
  a = 1;
  switch (a) {
  case 1: puts("case 1"); goto done;
  case 2: puts("case 2"); goto done;
  }
done: ;
}