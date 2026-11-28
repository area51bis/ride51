/*
 * ide/build/IDEDiagnosticNavigator.h - Who takes the user to a diagnostic
 * chosen in a panel (the build output, the problems): the IDE's builder,
 * which opens its file at its line.
 */
#ifndef IDE_BUILD_DIAGNOSTIC_NAVIGATOR_H
#define IDE_BUILD_DIAGNOSTIC_NAVIGATOR_H

class IDEDiagnosticNavigator {
public:
    virtual ~IDEDiagnosticNavigator();
    /* Diagnostic `index` of the last build was chosen. */
    virtual void showDiagnostic(int index) = 0;
};

#endif /* IDE_BUILD_DIAGNOSTIC_NAVIGATOR_H */
