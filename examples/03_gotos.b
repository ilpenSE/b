main()
{
  extrn puts;

  if (1) goto label1;
  else goto label2;

label1:
  puts("label1");
label2: {
  puts("label2");
}
}
