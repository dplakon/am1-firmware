// Arduino checks this weak C hook before setup() and otherwise confirms immediately.
extern "C" bool verifyRollbackLater() {
  return true;
}
