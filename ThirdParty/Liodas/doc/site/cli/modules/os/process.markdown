^title Process Class

The Process class lets you work with operating system processes, including the
currently running one.

## Static Methods

### **allArguments**

The list of command-line arguments that were passed when the Liodas process was
spawned. This includes the Liodas executable itself, the path to the file being
run (if any), and any other options passed to Liodas itself.

If you run:

    $ liodas file.liodas arg

This returns:

<pre class="snippet">
System.print(Process.allArguments) //> ["liodas", "file.liodas", "arg"]
</pre>

### **arguments**

The list of command-line arguments that were passed to your program when the
Liodas process was spawned. This does not include arguments handled by Liodas
itself.

If you run:

    $ liodas file.liodas arg

This returns:

<pre class="snippet">
System.print(Process.arguments) //> ["arg"]
</pre>