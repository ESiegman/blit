// What every target's files include.
class Instruction {
  string Namespace = "";
  string AsmString = "";
  list<string> Predicates = [];
  int Size = 0;
  bit isCommutable = 0;
}

class Register<string n> {
  string AsmName = n;
}
