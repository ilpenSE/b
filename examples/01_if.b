/* If-else test case for compiler */

main()
{
  extrn puts;
  if (!1) puts("true");
  else puts("false");

  if (1) puts("if");
  else if (2) puts("else if");
  else puts("else");

  if (1) {}
  if (1) {} else {}
  if (1) ;
  if (1) ; else ;
}